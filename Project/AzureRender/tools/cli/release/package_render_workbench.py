"""Package and check the private, local-only Windows Render Pipeline Workbench."""

import argparse
from contextlib import ExitStack
import json
import math
import os
from pathlib import Path
import re
import runpy
import shutil
import stat
import subprocess
import tempfile

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.release"

from ..maintenance import artifact_budget
from . import study_launcher
from ..maintenance.artifact_cleanup import inspect_tree
from ..maintenance.artifact_maintenance import database, digest, managed_environment, real_path, rows, write_json
from .build_game import read_json, verify_notices
from workbench_host import check_pass_timings


ROOT = Path(__file__).resolve().parents[3]
BUILD = ROOT / "build"
RELEASE = BUILD / "ninja-msvc-release"
STUDY = ROOT / "projects/npr-study"
DIST = ROOT / "dist/npr-workbench"
SHARE = Path("share/AzureRender")
MANIFEST = "workbench-manifest.json"
SMOKE_FRAMES = 32
RESOURCE_PATHS = {"Shader directory": "shaders", "Public demo": "assets_public/test_model.gltf",
                  "Ramp profile": "assets_public/toon_ramp_profiles.json",
                  "Ramp atlas": "assets_public/toon_ramp_atlas.ppm",
                  "Showcase looks": "assets_public/showcase_looks.json"}
PUBLIC = ("fonts/NotoSansCJKsc-Regular.otf", "fonts/LatoLatin-Regular.ttf", "test_model.gltf",
          "toon_ramp_profiles.json", "toon_ramp_atlas.ppm", "showcase_looks.json", "face_sdf_v1.png")
LAUNCHER = r"""@echo off
setlocal EnableExtensions DisableDelayedExpansion
cd /d "%~dp0" || exit /b 1
set "AZURERENDER_RESOURCE_ROOT=%~dp0share\AzureRender"
set "AZURERENDER_EDITOR_CONFIG=%~dp0project\.azure\workbench-editor"
set "AZURERENDER_EDITOR_WORKSPACE=workbench"
set "AZURERENDER_EDITOR_UI_ACTIONS=%AZURE_STUDY_REPLAY%"
set "AZURERENDER_EDITOR_DPI="
set "VK_LOADER_LAYERS_DISABLE=~implicit~"
set "AZURERENDER_PIPELINE_CHECKPOINTS=1"
set "AZURERENDER_PARALLEL_SCENE_PREPARATION=1"
set "AZURERENDER_PARALLEL_MATERIAL_PIPELINES=1"
"%~dp0bin\AzureRender.exe" --editor-project "%~dp0project\project.azureproject" --width 1600 --height 900 --set editor.scale=0.82 --set editor.language=1 --gpu-timing %*
exit /b %errorlevel%
""".replace("\n", "\r\n").encode("ascii")
USAGE = """渲染管线工作台

双击 OpenStudy.exe 进入答辩演示，双击 OpenWorkbench.exe 进入完整工作台。
OpenWorkbench.cmd 供命令行回放使用。编辑器偏好与缓存保存在 project/.azure/。
启动后直接进入 Portrait。三个镜头均使用已校正的待机姿态。
点击 Study Focus 聚焦角色，在 NPR Study 选择 Detail 或 Path Compare。
切换镜头会保留渲染路径、折痕描边、局部补光强度与视口工具栏设置。
点击 Render Pipeline Workbench 可返回完整工作台。
工作台预览和草稿的操作说明见原仓库 docs/runtime/workbench-presets.md。

本目录含私有模型、纹理、动作和材质。仅供项目持有人在本机非商用研究与答辩使用。
请勿上传、公开发布或随论文分发本目录。素材来源及摘要见 project/inputs.json。
程序与资源摘要见 workbench-manifest.json。第三方许可位于 share/AzureRender/licenses/。
Microsoft VC143 运行库来自本机构建工具，使用受相应 Microsoft 许可约束。
"""


def require(condition, message):
    if not condition:
        raise ValueError(str(message))


def relative(name):
    require(isinstance(name, str) and re.fullmatch(r"[A-Za-z0-9_+./-]+", name)
            and all(part and not part.endswith(".") and not Path(part).is_reserved()
                    for part in name.split("/")), f"Invalid package path: {name!r}")
    return Path(name)


def regular_file(path):
    info = path.lstat()
    require(stat.S_ISREG(info.st_mode) and
            not getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT,
            f"Expected regular file: {path}")
    return info


def active_run(path):
    run = real_path(path)
    require(run.parent == BUILD / "runs" and run.is_dir(), "Expected a direct build/runs task")
    with database(BUILD) as db:
        require(rows(db).get(run.name, {}).get("status") == "active", "Expected an active task")
    return run


def budget(run, planned):
    result = artifact_budget.check(BUILD, run=run, planned=planned)
    require(result["allowed"], result["reasons"])


def project_files(project, verified=None, *, presentation=False):
    """Keep the study's own scene contract and input lock as the authority."""
    verify = runpy.run_path(str(real_path(STUDY / "verify.py")))["verify"]
    verify(real_path(project), presentation=presentation)
    settings = read_json(project / "project.azureproject")
    require(settings["mounts"] == [{"name": "assets", "path": "assets"}], "Unexpected study mount")
    files = ["project.azureproject", "inputs.json", "npr-study.json", "config/engine-settings.json",
             "assets/idle.json"]
    study = read_json(project / "npr-study.json")
    if "posePreset" in study:
        files.append("config/expression-" + study["posePreset"]["name"] + ".json")
    for scene in study["scenes"]:
        files.append("assets/" + scene["file"].removeprefix("assets:/"))
    lock = read_json(project / "inputs.json")
    require(lock["schemaVersion"] == 1, "Unsupported input lock")
    for item in lock["files"]:
        relative(item["source"])
        name = "assets/local/" + item["target"]
        target = relative(name)
        if verified is None:
            source = real_path(project / target)
            actual = (source.stat().st_size, digest(source))
        else:
            # Every package file has just been hashed. Match the verified bytes to the study lock too.
            actual = verified.get(target)
        require(actual == (item["bytes"], item["sha256"]), f"Local study input mismatch: {name}")
        files.append(name)
    require(len(files) == len({name.casefold() for name in files}), "Duplicate study path")
    return [relative(name) for name in files]


def release_files():
    cache = (RELEASE / "CMakeCache.txt").read_text(encoding="utf-8")
    config = dict(re.findall(r"^(\w+):\w+=(.*)$", cache, re.MULTILINE))
    require(config["CMAKE_BUILD_TYPE"] == "Release" and real_path(config["CMAKE_HOME_DIRECTORY"]) == ROOT,
            "Expected the current Release configuration")
    redist = real_path(Path(config["AZURE_MSVC_REDIST_ROOT"]) / "x64")
    crt = real_path(redist / "Microsoft.VC143.CRT")
    ports = real_path(Path(config["VCPKG_INSTALLED_DIR"]) / config["VCPKG_TARGET_TRIPLET"] / "bin")
    files = {Path("bin/AzureRender.exe"): (RELEASE / "AzureRender.exe", "msvc-release")}
    for dll in RELEASE.glob("*.dll"):
        require(digest(real_path(ports / dll.name)) == digest(real_path(dll)), f"Unverified DLL: {dll.name}")
        files[Path("bin") / dll.name] = (dll, "vcpkg/" + config["VCPKG_TARGET_TRIPLET"])
    for dll in crt.glob("*.dll"):
        files[Path("bin") / dll.name] = (dll, "Microsoft.VC143.CRT")
    # DirectXTex.dll imports the MSVC OpenMP runtime in addition to the standard CRT.
    omp = real_path(redist / "Microsoft.VC143.OpenMP/vcomp140.dll")
    regular_file(omp)
    files[Path("bin") / omp.name] = (omp, "Microsoft.VC143.OpenMP")
    for name in PUBLIC:
        files[SHARE / "assets_public" / name] = (ROOT / "assets_public" / name, "assets_public")
    for name in project_files(STUDY):
        files[Path("project") / name] = (STUDY / name, "projects/npr-study")
    return real_path(config["CMAKE_COMMAND"]), files


def install_components(cmake, stage):
    env = managed_environment(stage.parent)
    env.pop("DESTDIR", None)
    for component in ("AzureNotices", "RuntimeShaders"):
        subprocess.run([cmake, "--install", RELEASE, "--config", "Release", "--component", component,
                        "--prefix", stage], cwd=stage.parent, env=env, check=True,
                       stdout=subprocess.DEVNULL, timeout=180)
    share = stage / SHARE
    require(digest(share / "runtime-build.json") == digest(RELEASE / "runtime-build-Release.json"),
            "Installed metadata differs from Release")
    sources = {SHARE / "runtime-build.json": "AzureNotices"}
    for name in read_json(share / "runtime-build.json")["noticeDigests"]:
        sources[SHARE / "licenses" / relative(name)] = "AzureNotices"
    source_shaders = real_path(RELEASE / "shaders")
    for shader in real_path(share / "shaders").glob("*.spv"):
        source = source_shaders / shader.name
        regular_file(shader)
        regular_file(source)
        require(digest(shader) == digest(source), f"Shader changed during install: {shader.name}")
        sources[shader.relative_to(stage)] = "RuntimeShaders"
    return sources


def checked_inventory(root):
    """Verify a package against its own inventory, including a previous launcher revision."""
    require("npr-study-live" not in root.as_posix().casefold().split("/"), "Frozen directory")
    source = real_path(root / MANIFEST)
    require(regular_file(source).st_nlink == 1, "Shared package manifest")
    fingerprint = digest(source)
    manifest = read_json(source)
    require(manifest["schemaVersion"] == 1 and manifest["usage"] == "local-noncommercial"
            and manifest["entry"] in ("OpenWorkbench.cmd", "OpenStudy.exe"), "Unsupported workbench manifest")
    inspect_tree(root)  # Include generated editor preferences and cache directories in the link check.
    inventory = {}
    checked_parents = set()
    for entry in manifest["files"]:
        path = relative(entry["path"])
        require(path not in inventory and path != Path(MANIFEST) and entry["source"],
                f"Duplicate or incomplete entry: {path}")
        require(path.parts[0] in ("bin", "share", "project") or
                path.as_posix() in ("OpenWorkbench.cmd", "LOCAL-USE.txt", *study_launcher.ENTRIES),
                f"Unexpected package file: {path}")
        require(not path.is_relative_to(SHARE / "captures") and not path.is_relative_to("project/.azure"),
                f"User file in package inventory: {path}")
        # The inventory contains hundreds of shaders in one folder. The full tree
        # has just been scanned, so check each parent chain once and every leaf.
        file = root / path
        if file.parent not in checked_parents:
            require(real_path(file.parent) == file.parent, f"Unexpected package folder: {path}")
            checked_parents.add(file.parent)
        info = regular_file(file)
        require(info.st_nlink == 1 and info.st_size == entry["size"], f"File changed: {path}")
        actual = digest(file)
        require(actual == entry["sha256"], f"File changed: {path}")
        inventory[path] = info.st_size, actual
    require(fingerprint == digest(source), "Package manifest changed during verification")
    return manifest, inventory, fingerprint


def verify_package(directory):
    root = real_path(directory)
    manifest, inventory, fingerprint = checked_inventory(root)
    paths = inventory.keys()
    project_digests = {path.relative_to("project"): item for path, item in inventory.items()
                       if path.parts[0] == "project"}
    required = {Path("OpenWorkbench.cmd"), Path("LOCAL-USE.txt"), Path("bin/AzureRender.exe"),
                Path("bin/msvcp140.dll"), Path("bin/vcruntime140.dll"), Path("bin/glfw3.dll"),
                SHARE / "runtime-build.json", SHARE / "shaders/editor_ui.frag.spv"}
    required.update(SHARE / "assets_public" / name for name in PUBLIC)
    presentation = manifest.get("presentation") == "upright-lines"
    if manifest["entry"] == "OpenStudy.exe":
        required.add(Path("bin/vcomp140.dll"))
        require(presentation and manifest.get("background") == "rdc-upright-line-space-2",
                "Unexpected study background")
        required.update(Path(name) for name in study_launcher.ENTRIES)
        required.update(SHARE / "shaders" / (name + ".frag.spv") for name in
                        ("background", "background_samples", "background_bindless", "background_bindless_samples"))
        require(inventory.get(Path("OpenStudy.exe")) == inventory.get(Path("OpenWorkbench.exe")),
                "Study launcher mismatch")
    required.update(Path("project") / path for path in project_files(root / "project", project_digests,
                                                                   presentation=presentation))
    require(all(Path("project") / name in required for name in project_digests), "Unexpected managed project file")
    if presentation:
        required.update(SHARE / "shaders" / (name + ".frag.spv")
                        for name in ("inner_outline", "npr_light", "npr_subpass", "npr_dynamic"))
    share = root / SHARE
    metadata = read_json(share / "runtime-build.json")
    require(metadata["schemaVersion"] == 1 and metadata["platform"] == "Windows" and
            metadata["architecture"] == "x64" and metadata["configuration"] == "Release",
            "Expected a Windows x64 Release installation")
    required.update(SHARE / "licenses" / relative(name) for name in metadata["noticeDigests"])
    require(required <= paths, f"Missing entries: {required - paths}")
    verify_notices(share, metadata)
    require((root / "OpenWorkbench.cmd").read_bytes() == LAUNCHER, "Unexpected launcher")
    require((root / "LOCAL-USE.txt").read_text(encoding="utf-8-sig") == USAGE, "Invalid local-use notice")
    for folder in ("bin", "share"):
        actual = {p.relative_to(root) for p in (root / folder).rglob("*") if p.is_file()}
        expected = {p for p in paths if p.parts[0] == folder}
        # The editor may save viewport captures beneath the resource root.
        require({p for p in actual if not p.is_relative_to(SHARE / "captures")} == expected,
                f"Unexpected files in {folder}")
    return dict(files=len(paths), editorSha256=digest(root / "bin/AzureRender.exe"),
                manifestSha256=fingerprint, notices=len(metadata["noticeDigests"]),
                shaders=sum(p.suffix == ".spv" for p in paths))


def apply_presentation(stage, run, sources):
    require(os.environ.get("AZURE_DISPATCH_SERIAL") == "1", "Use dispatch for shader compilation")
    preview = runpy.run_path(str(ROOT / "experiments/thesis/tools/npr_study/presentation_preview.py"))
    preview["configure_project"](stage / "project")
    shaders = preview["compile_shaders"](stage / SHARE, run / "presentation-shaders")
    for path in sources:
        if ((path.parent == SHARE / "shaders" and path.name in shaders)
                or path in (Path("project/npr-study.json"), Path("project/assets/idle.json"))
                or path.suffix == ".azurelevel"):
            sources[path] = "presentation_preview.py (upright-lines)"
    study_launcher.build_entries(stage, run, sources)


def write_inventory(stage, sources):
    records = [dict(path=path.as_posix(), source=source, size=(stage / path).stat().st_size,
                    sha256=digest(stage / path)) for path, source in sorted(sources.items())]
    policy = dict(entry="OpenWorkbench.cmd")
    if Path("OpenStudy.exe") in sources:
        policy.update(entry="OpenStudy.exe", background="rdc-upright-line-space-2",
                      launcherSourceSha256=digest(study_launcher.SOURCE))
    write_json(stage / MANIFEST, dict(schemaVersion=1, usage="local-noncommercial", **policy,
                                     presentation="upright-lines", toolSha256=digest(__file__), files=records))


def pack(task, *, stage_only=False):
    run = active_run(task)
    destination = run / "npr-workbench" if stage_only else DIST
    require(not real_path(destination).exists(), f"Refusing to overwrite {destination}")
    cmake, files = release_files()
    planned = sum(real_path(file).stat().st_size for file, _ in files.values())
    planned += sum(p.stat().st_size for p in (RELEASE / "shaders").glob("*.spv"))
    budget(run, planned + 32 * 2**20)
    temporary = real_path(run / "tmp")
    temporary.mkdir(exist_ok=True)
    stage = Path(tempfile.mkdtemp(prefix="workbench-", dir=temporary))
    sources = install_components(cmake, stage)
    budget(run, sum(file.stat().st_size for file, _ in files.values()) + 4 * 2**20)
    for path, (source, label) in sorted(files.items()):
        target = stage / path
        target.parent.mkdir(parents=True, exist_ok=True)
        with real_path(source).open("rb") as reader, target.open("xb") as writer:
            shutil.copyfileobj(reader, writer)
        require(digest(source) == digest(target), f"Input changed during copy: {path}")
        sources[path] = label
    (stage / "OpenWorkbench.cmd").write_bytes(LAUNCHER)
    (stage / "LOCAL-USE.txt").write_text(USAGE, encoding="utf-8-sig")
    for name in ("OpenWorkbench.cmd", "LOCAL-USE.txt"):
        sources[Path(name)] = "tools/cli/release/package_render_workbench.py"
    apply_presentation(stage, run, sources)
    write_inventory(stage, sources)
    report = verify_package(stage)
    real_path(destination.parent).mkdir(exist_ok=True)
    # A failed candidate stays in the managed task. Windows rename refuses an existing destination.
    require(not real_path(destination).exists(), "Output appeared during packaging")
    stage.rename(destination)
    return dict(output=destination.relative_to(ROOT).as_posix(), **report)


def refresh(task):
    """Install a verified staged package without replacing unlisted user data."""
    run = active_run(task)
    stage, live = real_path(run / "npr-workbench"), real_path(DIST)
    candidate = verify_package(stage)
    manifest = read_json(stage / MANIFEST)
    require(manifest.get("presentation") == "upright-lines" and
            digest(stage / MANIFEST) == candidate["manifestSha256"], "Expected a verified presentation package")
    new = {relative(row["path"]): (row["size"], row["sha256"]) for row in manifest["files"]}
    _, old, fingerprint = checked_inventory(live)
    for path in old.keys() - new.keys():
        # Retire the previous generated startup, never an additional project asset.
        require(path.parts[0] in ("bin", "share") or path == Path("project/config/presentation.json"),
                f"Refusing to remove a project file: {path}")
    for path in new.keys() - old.keys():
        require(not (live / path).exists(), f"Refusing to replace an unlisted file: {path}")
    changed = sorted(path for path in old.keys() | new.keys() if old.get(path) != new.get(path))
    if not changed and fingerprint == candidate["manifestSha256"]:
        return dict(updated=0, **verify_package(live))
    # Prepare all copies before disturbing a live file. The old manifest travels last.
    index = Path(MANIFEST)
    old[index] = (live / index).stat().st_size, fingerprint
    new[index] = (stage / index).stat().st_size, candidate["manifestSha256"]
    order = [*changed, index]
    budget(run, sum(new[path][0] for path in order if path in new))
    transaction = Path(tempfile.mkdtemp(prefix="workbench-refresh-", dir=run))
    for path in order:
        if path in new:
            incoming = transaction / "incoming" / path
            incoming.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(stage / path, incoming)
            require(digest(incoming) == new[path][1], f"Staged file changed: {path}")
    with ExitStack() as rollback:
        for path in order:
            target = live / path
            if path in old:
                saved = transaction / "before" / path
                saved.parent.mkdir(parents=True, exist_ok=True)
                target.rename(saved)
                rollback.callback(saved.rename, target)
                require(digest(saved) == old[path][1], f"Live file changed: {path}")
            if path in new:
                incoming = transaction / "incoming" / path
                target.parent.mkdir(parents=True, exist_ok=True)
                incoming.rename(target)
                rollback.callback(target.rename, incoming)
        require(verify_package(live) == candidate, "Published inventory differs from candidate")
        rollback.pop_all()
    return dict(updated=len(changed), recovery=str(transaction / "before"), **candidate)


def launch(directory, output):
    require(os.environ.get("AZURE_DISPATCH_SERIAL") == "1", "Run the GPU check through dispatch.py")
    root, out = real_path(directory), real_path(output)
    before = verify_package(root)
    require(not out.exists() and not out.is_relative_to(root), "Choose a fresh, separate output folder")
    run = next((p for p in out.parents if p.parent == BUILD / "runs"), None)
    require(run and not re.search(r'[&|<>^%!"()]', str(out)), "Expected a command-safe build/runs path")
    budget(active_run(run), 256 * 2**20)
    out.mkdir(parents=True)
    env = managed_environment(run / "tmp", {k: v for k, v in os.environ.items()
                                            if not k.startswith(("AZURERENDER_", "AZURE_RENDER_", "VK_"))})
    windows = Path(os.environ["SystemRoot"])
    env.update(PATH=os.pathsep.join(map(str, [windows / "System32", windows])))
    command = [windows / "System32/cmd.exe", "/d", "/c", "OpenWorkbench.cmd", "--smoke-frames", str(SMOKE_FRAMES),
               "--editor-close-policy", "discard", "--runtime-report", out / "runtime.json"]
    with (out / "editor.log").open("xb") as log:
        process = subprocess.Popen(command, cwd=root, env=env, stdout=log, stderr=subprocess.STDOUT,
                                   creationflags=subprocess.CREATE_NO_WINDOW)
        try:
            require(process.wait(timeout=180) == 0, f"Launcher failed. See {out / 'editor.log'}")
        except subprocess.TimeoutExpired:
            subprocess.run([windows / "System32/taskkill.exe", "/T", "/F", "/PID", str(process.pid)],
                           timeout=10, stdout=log, stderr=subprocess.STDOUT)
            process.wait(timeout=10)
            raise
    # The installed executable must find its assets by itself, even without the launcher's overrides.
    with (out / "resources.log").open("xb") as log:
        subprocess.run([root / "bin/AzureRender.exe", "--check-resources"], cwd=out,
                       env=dict(env, AZURERENDER_EDITOR_CONFIG=str(out / "resource-config")),
                       stdout=log, stderr=subprocess.STDOUT, creationflags=subprocess.CREATE_NO_WINDOW,
                       timeout=15, check=True)
    receipt = dict(schemaVersion=1, package=str(root), before=before, exitCode=process.returncode,
                   resourcesSha256=digest(out / "resources.log"),
                   runtimeSha256=digest(out / "runtime.json"), logSha256=digest(out / "editor.log"))
    write_json(out / "launch.json", receipt)
    return receipt


def check_launch(directory, output):
    """Verify the completed process and its files without another GPU session."""
    root, out = real_path(directory), real_path(output)
    run = next((p for p in out.parents if p.parent == BUILD / "runs"), None)
    require(run and not out.is_relative_to(root), "Expected separate build/runs launch evidence")
    receipt = read_json(real_path(out / "launch.json"))
    require(receipt["schemaVersion"] == 1 and receipt["exitCode"] == 0
            and Path(receipt["package"]).samefile(root), "Wrong package or unsuccessful launch")
    before = receipt["before"]
    require(digest(real_path(out / "runtime.json")) == receipt["runtimeSha256"] and
            digest(real_path(out / "resources.log")) == receipt["resourcesSha256"] and
            digest(real_path(out / "editor.log")) == receipt["logSha256"], "Launch evidence changed")
    log = (out / "editor.log").read_text(encoding="utf-8", errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log, "Missing clean shutdown")
    for marker in ("Validation Error", "Validation Warning", "VUID-", "[imgui-error]", "Lit surface fallback:"):
        require(marker not in log, f"{marker} in editor log")
    lines = (out / "resources.log").read_text(encoding="utf-8").splitlines()
    for label, relative_path in RESOURCE_PATHS.items():
        prefix = label + ": "
        reported = [Path(line[len(prefix):]) for line in lines if line.startswith(prefix)]
        require(len(reported) == 1 and reported[0].is_absolute() and
                reported[0].resolve() == root / SHARE / relative_path, f"Unexpected resource location: {label}")
    report = read_json(out / "runtime.json")
    ws, data = report["editorWorkspace"], report["renderTelemetry"]
    project = root / "project/project.azureproject"
    require(Path(ws["project"]["path"]).samefile(project), "The launcher opened a different project")
    require(ws["version"] == 4 and ws["preset"] == "workbench" and not ws["uiErrors"] and not ws["dirty"],
            "Invalid workspace, UI errors or dirty level")
    for name in ("viewport", "render-graph", "environment", "inspector", "animation", "workbench-presets", "npr-study"):
        panel = ws["panels"][name]
        require(panel["open"] and panel["docked"], f"Missing docked panel: {name}")
    require("graph.canvas" in ws["widgets"] and "viewport.image" in ws["widgets"], "Missing canvas or viewport")
    settings = ws["settings"]
    require(settings["editor.language"]["value"] == 1 and
            math.isclose(settings["editor.scale"]["value"], .82, abs_tol=1e-6),
            "The launcher did not apply the English catalog and interface scale")
    rendered = re.search(r"Rendered frames: (\d+)", log)
    require(rendered and int(rendered.group(1)) == data["submission"] == SMOKE_FRAMES,
            "The editor did not publish every smoke frame before shutdown")
    graph = data["graph"]
    timed = check_pass_timings(data)
    require(any(len(g["members"]) == 2 and all(i in timed for i in g["members"]) for g in graph["groups"]),
            "Missing active, measured two-pass group")
    scene = read_json(project)["startupScene"]
    require(report["nprStudy"]["active"] and report["nprStudy"]["scene"] == scene, "Unexpected study scene")
    require(verify_package(root) == before, "Packaged inputs changed during launch")
    result = dict(**before, preset=ws["preset"], scene=scene, submission=data["submission"],
                   project=ws["project"]["path"], language=settings["editor.language"]["value"],
                   passes=len(graph["executionOrder"]), measuredPasses=len(timed), groups=len(graph["groups"]),
                   resourcesSha256=receipt["resourcesSha256"], runtimeSha256=digest(out / "runtime.json"))
    checked = real_path(out / "check.json")
    if checked.exists():
        require(read_json(checked) == result, "Existing verification result differs")
    else:
        write_json(checked, result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    packaging = commands.add_parser("pack")
    packaging.add_argument("--run", type=Path, required=True)
    packaging.add_argument("--stage-only", action="store_true",
                           help="Keep the verified candidate under the active task for a separate launch check")
    refresh_cmd = commands.add_parser("refresh", help="Update only verified files from the staged candidate")
    refresh_cmd.add_argument("--run", type=Path, required=True)
    for command in ("verify", "launch", "check-launch", "smoke"):
        sub = commands.add_parser(command)
        sub.add_argument("--package", type=Path, default=DIST)
        if command != "verify":
            sub.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    try:
        require(os.name == "nt", "This package targets Windows")
        if args.command == "pack":
            result = pack(args.run, stage_only=args.stage_only)
        elif args.command == "refresh":
            result = refresh(args.run)
        elif args.command == "verify":
            result = verify_package(args.package)
        else:
            if args.command in ("launch", "smoke"):
                result = launch(args.package, args.output)
            if args.command != "launch":
                result = check_launch(args.package, args.output)
        status = "pending-verification" if args.command == "launch" else "passed"
        print(json.dumps(dict(status=status, **result), ensure_ascii=False))
    except (OSError, ValueError, RuntimeError, KeyError, TypeError, subprocess.SubprocessError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    main()
