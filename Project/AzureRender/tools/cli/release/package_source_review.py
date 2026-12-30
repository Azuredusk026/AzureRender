"""Build and check the render-only source archive from a single Git commit."""

import argparse
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import posixpath
import re
import stat
import subprocess
from urllib.parse import unquote, urlsplit
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


MANIFEST = "source-manifest.json"
MAX_BYTES = 64 * 1024 * 1024
ENTRY_POINTS = {
    "examples/render-only/ReviewRoot.cmake": "CMakeLists.txt",
    "examples/render-only/README.md": "README.md",
}
REQUIRED = set(ENTRY_POINTS) | set("""
vcpkg.json THIRD_PARTY_NOTICES.md docs/architecture/frame-walkthrough.md
cmake/AzureDependencies.cmake cmake/AzureEngine.cmake cmake/AzureCharacterPrograms.cmake
cmake/AzureMaterialVariants.cmake cmake/AzureSceneShaders.cmake cmake/AzureShaderModules.cmake
cmake/AzureShaderPrograms.cmake cmake/windows-application.manifest
cmake/AzurePluginCatalog.cmake cmake/AzurePluginCatalog.hpp.in
src/app/cmake/ApplicationTargets.cmake src/render/RenderGraph.cpp shaders/mesh.frag
examples/render-only/CMakeLists.txt examples/render-only/RenderOnlyModule.cpp
examples/render-only/create_demo.py tests/python/engine_paths.py tests/python/test_render_review_demo.py tools/package_source_review.py tools/cli/release/__init__.py tools/cli/release/package_source_review.py
tools/spirv_layout.py tests/python/test_scene_shader_layout.py tools/render_capture_layout.py
tools/cli/__init__.py tools/cli/assets/__init__.py
tools/compile_shader_module.py tools/cli/assets/compile_shader_module.py
tools/generate_shader_types.py tools/cli/assets/generate_shader_types.py
shaders/modules/shared-layout.json
examples/render-graph/main.cpp examples/render-graph/check_schedule.cpp examples/render-graph/README.md
examples/render-graph/CMakeLists.txt examples/render-graph/inspect.html
tests/cmake/RenderEssentials.cmake tests/RenderGraphBlackboardTests.cpp tests/RenderGraphTests.cpp
tests/render/UniversalFrameDataTests.cpp tests/BloomPyramidTests.cpp
docs/acceptance/render-core/view.json
tests/RenderGraphResourceTests.cpp tests/RenderGraphGroupTests.cpp tests/ClusteredLightGridTests.cpp tests/ClusteredLightReceiverTests.cpp
tests/ComputePassTests.cpp tests/NullRhiTests.cpp tests/NullRhiPassTests.cpp tests/ViewBatchingTests.cpp
tests/SceneMaterialFrameTests.cpp
tests/RenderOnlyProjectTests.cpp tests/ScreenEffectsTests.cpp tests/HudGeometryTests.cpp tests/support/Check.hpp
tests/VulkanDeviceOptionsTests.cpp tests/CommandLineTests.cpp tests/DisplayPipelinesTests.cpp
tests/HotReloadTests.cpp tests/ProcessRunnerTests.cpp
tools/MaterialValidator.cpp tools/metagen/main.cpp tools/procedural/main.cpp
tools/asset-exchange/main.cpp tools/animation/AzureOzzBake.cpp tools/cloth/PanelTool.cpp
tools/msvc_env.bat tools/generate_script_bindings.py tools/cli/release/generate_script_bindings.py tools/fix_msvc_deps_prefix.py
tools/cli/maintenance/__init__.py tools/cli/maintenance/fix_msvc_deps_prefix.py
managed/EngineBindings/AzureObject.g.cs managed/EngineBindings/BindingContract.g.cs
schemas/script_bindings.json
assets_public/test_model.gltf assets_public/showcase_looks.json assets_public/toon_ramp_atlas.ppm
assets_public/toon_ramp_profiles.json assets_public/brand/azure-mark.svg
assets_public/fonts/NotoSansCJKsc-Regular.otf assets_public/fonts/NotoSansCJK-LICENSE.txt
assets_public/fonts/LatoLatin-Regular.ttf assets_public/fonts/RmlUi-Sample-Fonts-LICENSE.txt
third_party/gknextengine/LICENSE.txt third_party/nanosvg/LICENSE.txt third_party/imgui/LICENSE.txt
third_party/ImGuizmo/LICENSE.txt third_party/ImViewGuizmo/LICENSE.txt shaders/third_party/fsr1/license.txt
""".split())
DIRECTORIES = {
    "src": {".cpp", ".hpp", ".inc", ".cmake"},
    "shaders": {".glsl", ".comp", ".vert", ".frag", ".slang", ".hlsl"},
    "shaders/third_party/fsr1": {".h"},
    "cmake/vcpkg-overlays": {".cmake", ".patch", ".json"},
    "third_party/imgui": {".cpp", ".h"},
    "third_party/ImGuizmo": {".cpp", ".h", ".json"},
    "third_party/ImViewGuizmo": {".h", ".json"},
    "third_party/nanosvg": {".h", ".json"},
    "docs/licenses": {".txt", ".json"},
}


def selected(name):
    if name in REQUIRED:
        return True
    path = PurePosixPath(name)
    if path.as_posix() != name or not re.fullmatch(r"[\w./+-]+", name) or path.is_absolute():
        return False
    if any(p.startswith(".") or p.endswith(".") or p in {"tests", "build", "assets_private", "obj"}
           or re.fullmatch(r"(?i:con|prn|aux|nul|com[1-9]|lpt[1-9])", p.split(".")[0])
           for p in path.parts):
        return False
    # The traced disk shader references an external implementation. Keep the
    # entire example out of this bundle until its source terms are documented.
    if name.startswith(("shaders/blackhole", "src/scenes/BlackholeSceneRenderer")):
        return False
    if name.startswith("src/") and path.name == "CMakeLists.txt":
        return True
    return any(name.startswith(directory + "/") and path.suffix in suffixes
               for directory, suffixes in DIRECTORIES.items())


def committed_files(root, revision):
    def git(*args, data=None):
        return subprocess.check_output(["git", "-C", str(root), *args], input=data)

    commit = git("rev-parse", "--verify", "--end-of-options", revision + "^{commit}").decode().strip()
    roots = sorted({p.split("/")[0] for p in REQUIRED | DIRECTORIES.keys()})
    entries = {}
    for row in git("ls-tree", "-rlz", commit, "--", *roots).split(b"\0"):
        if not row:
            continue
        metadata, name = row.decode().split("\t", 1)
        if not selected(name):
            continue
        mode, kind, object_id, size = metadata.split()
        if kind != "blob" or mode not in {"100644", "100755"}:
            raise ValueError("Expected a regular source file: " + name)
        entries[name] = (object_id, int(size))
    missing = REQUIRED - entries.keys()
    if missing:
        raise ValueError("Missing source inputs: " + ", ".join(sorted(missing)))
    if sum(size for _, size in entries.values()) > MAX_BYTES:
        raise ValueError("Source selection exceeds the review budget")

    request = "".join(key + "\n" for key, _ in entries.values()).encode()
    stream = io.BytesIO(git("cat-file", "--batch", data=request))
    files = {}
    for name, (key, size) in entries.items():
        if stream.readline().decode().strip() != f"{key} blob {size}":
            raise ValueError("Git object differs from the selected tree: " + name)
        data = stream.read(size)
        if stream.read(1) != b"\n":
            raise ValueError("Truncated source: " + name)
        if name == "examples/render-only/README.md":
            data = data.replace(b"](../../", b"](")
        files[ENTRY_POINTS.get(name, name)] = data

    # Preserve links to the shipped sources. References to the larger workspace
    # remain useful as paths, but cannot be opened in the standalone tree.
    def notice_link(match):
        label, target = match.groups()
        if target.decode().partition("#")[0] in files:
            return match[0]
        return label + b" ('" + target + b"')"

    notice = "THIRD_PARTY_NOTICES.md"
    files[notice] = re.sub(rb"\[([^]]+)\]\(((?:docs|third_party)/[^)]+)\)", notice_link, files[notice])
    return commit, files


def describe(data):
    return {"bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def manifest(commit, files):
    return {"schemaVersion": 1, "commit": commit,
            "files": {name: describe(data) for name, data in files.items()}}


LOCAL_CONTENT = re.compile(
    rb"\b[a-z]:[\\/]+(?:users|projects|tools)[\\/]|assets_private[\\/]|-----BEGIN [A-Z ]*PRIVATE KEY-----",
    re.IGNORECASE,
)


def check_source(name, data, entries):
    if name.endswith((".otf", ".ttf", ".ppm")):
        return
    if LOCAL_CONTENT.search(data):
        raise ValueError("Local path or private content in " + name)
    if not name.endswith(".md"):
        return
    # Review documents use inline, relative Markdown links.
    for target in re.findall(r"\]\(([^)\n]+)\)", data.decode("utf-8")):
        url = urlsplit(target)
        if url.scheme in ("https", "http", "mailto") or target.startswith("#"):
            continue
        local = posixpath.normpath(posixpath.join(posixpath.dirname(name), unquote(url.path)))
        if url.scheme or url.netloc or local not in entries:
            raise ValueError(f"Unresolved documentation link in {name}: {target}")


def verify(path):
    with ZipFile(path) as archive:
        names = archive.namelist()
        if (len(set(n.casefold() for n in names)) != len(names) or MANIFEST not in names
                or any(stat.S_IFMT(item.external_attr >> 16) not in (0, stat.S_IFREG)
                       for item in archive.infolist())
                or sum(item.file_size for item in archive.infolist()) > MAX_BYTES + 1024 * 1024):
            raise ValueError("Invalid source archive inventory")
        report = json.loads(archive.read(MANIFEST))
        expected = {ENTRY_POINTS.get(name, name) for name in REQUIRED}
        entries = set(names) - {MANIFEST}
        if (not isinstance(report, dict) or report.get("schemaVersion") != 1
                or not re.fullmatch(r"[a-f0-9]{40}|[a-f0-9]{64}", str(report.get("commit")))
                or not isinstance(report.get("files"), dict)
                or not expected <= entries or entries != set(report["files"])):
            raise ValueError("Source manifest does not match the archive")
        for name in sorted(entries):
            if name not in expected and (name in ENTRY_POINTS or not selected(name)):
                raise ValueError("Unexpected source entry: " + name)
            data = archive.read(name)
            if describe(data) != report["files"][name]:
                raise ValueError("Source content differs from manifest: " + name)
            check_source(name, data, entries)
        return report


def verify_revision(path, root, revision):
    report = verify(path)
    if report != manifest(*committed_files(root, revision)):
        raise ValueError("Source archive differs from requested Git revision")
    return report


def package(root, output, revision="HEAD"):
    if output.exists():
        raise FileExistsError(output)
    commit, files = committed_files(root, revision)
    report = manifest(commit, files)
    files[MANIFEST] = (json.dumps(report, sort_keys=True, indent=2) + "\n").encode()
    stream = io.BytesIO()
    with ZipFile(stream, "w") as archive:
        for name, content in sorted(files.items()):
            entry = ZipInfo(name)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            archive.writestr(entry, content, compress_type=ZIP_DEFLATED, compresslevel=9)
    verify(stream)
    with output.open("xb") as dest:
        dest.write(stream.getbuffer())
    return verify(output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--output", type=Path)
    action.add_argument("--verify", type=Path)
    parser.add_argument("--revision", help="Git commit to export, or compare against during verification")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[3]
    if args.output:
        report = package(root, args.output, args.revision or "HEAD")
    elif args.revision:
        report = verify_revision(args.verify, root, args.revision)
    else:
        report = verify(args.verify)
    print(json.dumps({"commit": report["commit"], "files": len(report["files"]),
                      **describe((args.verify or args.output).read_bytes())}))


if __name__ == "__main__":
    main()
