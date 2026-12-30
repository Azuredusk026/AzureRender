"""Build a movable Windows game directory from a project and Release install tree."""
from __future__ import annotations
import argparse
import hashlib
import json
import math
import pathlib
import re
import shutil
import subprocess
import sys

if __package__:
    from .game_delivery import (BuildCancelled, OutputTransaction, Progress, archive_path, digest,
                               inventory, is_reparse, map_files, read_json, test_start, verify_archive,
                               walk_files, write_archive)
    from .game_public_assets import select_public_assets, verify_examples
else:
    # Installed Python has a restricted ._pth that omits the script directory.
    # Add only this tool's sibling modules, never the user's working directory.
    sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
    try:
        from game_delivery import (BuildCancelled, OutputTransaction, Progress, archive_path, digest,
                                   inventory, is_reparse, map_files, read_json, test_start, verify_archive,
                                   walk_files, write_archive)
        from game_public_assets import select_public_assets, verify_examples
    finally:
        sys.path.pop(0)

# Compatibility minimum for installations preceding the per-build inventory.
REQUIRED_LICENSES = [name + "-LICENSE.txt" for name in [
    "glfw3", "tinygltf", "stb", "openexr", "imath", "libdeflate", "openjph", "nlohmann-json",
    "joltphysics", "lua", "sol2", "rmlui", "miniaudio", "freetype", "libpng", "zlib", "bzip2", "brotli", "LatoLatin", "NanoSVG", "NotoSansCJK"]]
PRIVATE_NAMES = {"assets_private", "captures", "portfolio"}
GENERATED_NAMES = {".azure", ".git", "__pycache__"}
DEFAULT_VALIDATION_TIMEOUT_SECONDS = 1800


def _validated_timeout(value):
    if (isinstance(value, bool) or not isinstance(value, (int, float))
            or not 0 < value <= 3600 or not math.isfinite(value)):
        raise ValueError("Project validation timeout must be finite, greater than zero and at most 3600 seconds")
    return float(value)


def inside(root, relative):
    path = pathlib.Path(relative)
    if not relative or path.is_absolute() or path.drive or ":" in str(relative):
        raise ValueError(f"Expected a relative package path: {relative}")
    result = (root / path).resolve()
    if not result.is_relative_to(root.resolve()):
        raise ValueError(f"Path escapes its root: {relative}")
    return result


def project_content_root(directory, mount):
    """Select the same complete mount as Project::load, without copying its parent cache."""
    root = inside(directory, mount["path"])
    if "localPath" in mount:
        local = inside(directory, mount["localPath"])
        if local.exists():
            if not local.is_dir() or local == directory:
                raise ValueError(f"Invalid local mount directory: {local}")
            root = local
    if any(part in PRIVATE_NAMES for part in root.relative_to(directory).parts):
        raise ValueError(f"Private or generated export boundary: {root}")
    return root


def _exportable(item, is_dir):
    key = item.name.casefold()
    if key in GENERATED_NAMES or key.endswith(".tmp"):
        return False
    if key in PRIVATE_NAMES:
        raise ValueError(f"Private or generated export boundary: {item}")
    if not is_dir and key.endswith(".azmeta"):
        asset = item.with_suffix("")
        return asset.is_file() and asset.suffix.casefold() not in {".tmp", ".azmeta"}
    return True


def copy_tree(source, destination, progress, copied=None, *, omit=()):
    """Compute the first hash of immutable engine files while streaming the copy."""
    if source.name.casefold() in PRIVATE_NAMES:
        raise ValueError(f"Private or generated export boundary: {source}")
    destination.mkdir(parents=True, exist_ok=True)

    def include(item, is_dir):
        if not _exportable(item, is_dir):
            return False
        relative = item.relative_to(source)
        if relative.as_posix() in omit:
            return False
        if is_dir:
            (destination / relative).mkdir(exist_ok=True)
        return True

    def copy(row):
        item, size = row
        target = destination / item.relative_to(source)
        if copied is None:
            shutil.copy2(item, target)
            return target, None
        sha = hashlib.sha256()
        with item.open("rb") as src, target.open("xb") as dst:
            while data := src.read(1024 * 1024):
                sha.update(data)
                dst.write(data)
            if dst.tell() != size:
                raise ValueError(f"Runtime file changed while copying: {item}")
        return target, sha.hexdigest()

    for path, sha in map_files(copy, walk_files(source, include), progress):
        if copied is not None:
            copied[path] = sha


def validate_project(player, project, timeout=DEFAULT_VALIDATION_TIMEOUT_SECONDS):
    timeout = _validated_timeout(timeout)
    result = subprocess.run([str(player), "--project", str(project), "--check-project"],
        cwd=project.parent, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout)
    if result.returncode:
        raise ValueError("Project validation failed:\n" + result.stdout + result.stderr)


def verify_notices(share, metadata):
    if not isinstance(metadata, dict):
        raise ValueError("Invalid runtime build metadata")
    inventory = metadata.get("noticeDigests", {})
    if "noticeDigests" in metadata:
        if not isinstance(inventory, dict) or not inventory:
            raise ValueError("Invalid distribution notice inventory")
        seen = set()
        for name, expected in inventory.items():
            if (not re.fullmatch(r"(?:[a-zA-Z0-9_-]+/)*[a-zA-Z0-9][a-zA-Z0-9._+-]*\.(?:txt|json)", name)
                    or name.casefold() in seen or not isinstance(expected, str)
                    or not re.fullmatch(r"[0-9a-f]{64}", expected)):
                raise ValueError("Invalid distribution notice inventory")
            seen.add(name.casefold())
    for name in sorted(set(REQUIRED_LICENSES).union(inventory)):
        path = inside(share, "licenses/" + name)
        if not path.is_file():
            raise ValueError(f"Required distribution license is missing: {name}")
        if name in inventory and digest(path) != inventory[name]:
            raise ValueError(f"Distribution notice differs from the installed build: {name}")


def verify_package(directory, *, archive=False, progress=None):
    progress = progress or Progress()
    if is_reparse(pathlib.Path(directory)):
        raise ValueError("Package must be a regular directory")
    directory = pathlib.Path(directory).resolve()
    index = directory / "game_manifest.json"
    if is_reparse(index):
        raise ValueError("Package manifest must be a regular file")
    manifest = read_json(index)
    if (not isinstance(manifest, dict) or manifest.get("format") != "AzureGame v1"
            or manifest.get("schemaVersion") != 1 or not isinstance(manifest.get("entry"), str)):
        raise ValueError("Unsupported game package manifest")
    paths = {name: (size, sha) for name, size, sha in inventory(manifest)}
    required_files = ["bin/AzurePlayer.exe", "game/project.azureproject", "start-game.cmd",
        "share/AzureRender/assets_public/fonts/LatoLatin-Regular.ttf", "share/AzureRender/runtime-build.json",
        "share/AzureRender/shaders/game-ui.vert.spv", "share/AzureRender/shaders/game-ui.frag.spv"]
    if manifest["entry"].endswith(".exe"):
        required_files += [manifest["entry"], "game-launch.json"]
    if "launcher" in manifest:
        if manifest["launcher"] != "AzureGameLauncher.exe":
            raise ValueError("Unsupported command entry launcher")
        required_files.append(manifest["launcher"])
    for required in required_files:
        if required not in paths:
            raise ValueError(f"Game package is missing {required}")
    # Walk before opening any entry. Membership in this exact, link-free tree
    # also avoids resolving all the parent directories once for every shader.
    actual = {}
    for file, size in walk_files(directory):
        progress.poll()
        relative = file.relative_to(directory)
        name = relative.as_posix()
        if name in paths:
            actual[name] = file, size
        elif (file != index and relative.parts[0] != "captures"
              and relative.parts[:2] != ("game", ".azure")):
            raise ValueError(f"Unlisted game package file: {relative}")

    def verify(name):
        size, expected = paths[name]
        if name not in actual or actual[name][1] != size or digest(actual[name][0]) != expected:
            raise ValueError(f"Game package hash mismatch: {name}")

    for _ in map_files(verify, paths, progress):
        pass
    share = directory / "share/AzureRender"
    verify_notices(share, read_json(share / "runtime-build.json"))
    if "publicExamples" in manifest:
        verify_examples(manifest["publicExamples"], actual, progress)
    if archive:
        progress.begin("verify-archive")
        verify_archive(archive_path(directory), directory, manifest, directory.name, progress)
    return manifest


def _install_project(config, roots, project, candidate, progress):
    game = candidate / "game"
    game.mkdir()
    for mount, source in zip(config["mounts"], roots):
        copy_tree(source, game / mount["name"], progress)
        mount["path"] = mount["name"]
        mount.pop("localPath", None)
    (game / "project.azureproject").write_text(json.dumps(config, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    project_config = project.parent / "config"
    game_config = game / "config"
    for name in ("engine-settings.json", "reference-views.json"):
        source = project_config / name
        if source.exists() or source.is_symlink():
            if not source.is_file() or is_reparse(source) or is_reparse(project_config):
                raise ValueError(f"Project configuration must be a regular file: {name}")
            game_config.mkdir(exist_ok=True)
            shutil.copy2(source, game_config / name)
    if (project_config / "reference-views.json").is_file():
        reference_views = read_json(game_config / "reference-views.json")
        if not isinstance(reference_views, dict):
            raise ValueError("Project reference views must be a JSON object")
        if reference_views.get("objectVisibilityArithmetic") == "profile-v1":
            profile = project_config / "object-visibility-profile-v1.bin"
            if not profile.is_file() or is_reparse(profile):
                raise ValueError("Project visibility profile must be a regular file")
            shutil.copy2(profile, game_config / profile.name)
    return game


def build_game(project, install, output, replace=False, validator=None, *,
               validation_timeout=DEFAULT_VALIDATION_TIMEOUT_SECONDS, archive=False,
               test_launch=False, filter_examples=False, keep_examples=(), progress=None):
    if not filter_examples and keep_examples:
        raise ValueError("--keep-example requires --filter-examples")
    progress = progress or Progress()
    progress.begin("preflight")
    validation_timeout = _validated_timeout(validation_timeout)
    project, install = pathlib.Path(project).resolve(), pathlib.Path(install).resolve()
    requested_output = pathlib.Path(output).absolute()
    if requested_output.is_symlink() or (requested_output.exists() and is_reparse(requested_output)):
        raise ValueError("Package output must be a regular directory")
    output = requested_output.resolve()
    for source in [project.parent, install]:
        if output.is_relative_to(source) or source.is_relative_to(output):
            raise ValueError("Package output must be separate from its project and engine inputs")
    config = read_json(project)
    if (not isinstance(config, dict) or config.get("schemaVersion") != 1
            or not isinstance(config.get("id"), str) or not config["id"] or not config.get("name")):
        raise ValueError("Expected a version 1 game project")
    metadata = read_json(install / "share/AzureRender/runtime-build.json")
    if (not isinstance(metadata, dict) or metadata.get("configuration") != "Release"
            or metadata.get("architecture") != "x64"):
        raise ValueError("Windows game publishing requires a Release x64 install tree")
    transaction = OutputTransaction(output, config["id"], replace, archive, progress)
    if transaction.index_hash:
        verify_package(output, progress=progress)
    share = install / "share/AzureRender"
    player = install / "bin/AzurePlayer.exe"
    launcher = install / "bin/AzureGameLauncher.exe"
    if not launcher.is_file():
        raise ValueError("Installed native game launcher is missing")
    for file in [player, share / "assets_public/fonts/LatoLatin-Regular.ttf", share / "shaders/game-ui.vert.spv", share / "shaders/game-ui.frag.spv"]:
        if not file.is_file():
            raise ValueError(f"Required engine resource is missing: {file}")
    verify_notices(share, metadata)
    mounts = config.get("mounts")
    if not isinstance(mounts, list) or not mounts:
        raise ValueError("Project mounts must be a nonempty list")
    names = set()
    roots = []
    for mount in mounts:
        name = mount["name"]
        if name in names or name in PRIVATE_NAMES | {"engine"} or not name or any(c not in "abcdefghijklmnopqrstuvwxyz0123456789_" for c in name):
            raise ValueError("Invalid or duplicate project mount")
        names.add(name)
        roots.append(project_content_root(project.parent, mount))
    validate = validator or (lambda player, project: validate_project(player, project, timeout=validation_timeout))
    with transaction:
        candidate = transaction.temp
        progress.begin("project")
        game = _install_project(config, roots, project, candidate, progress)
        # Importers may write cache and asset IDs. Both checks operate on the
        # selected, portable mount snapshot, never on the author's original.
        progress.begin("validate-project")
        validate(player, game / "project.azureproject")
        if (game / ".azure").exists():
            shutil.rmtree(game / ".azure")
        progress.begin("runtime")
        (candidate / "bin").mkdir()
        shutil.copy2(player, candidate / "bin/AzurePlayer.exe")
        for dll in (install / "bin").glob("*.dll"):
            progress.check()
            if dll.name.lower() == "rmlui_debugger.dll":
                continue
            shutil.copy2(dll, candidate / "bin" / dll.name)
        title=config["name"]
        if not isinstance(title,str) or not title or any(c in '<>:"/\\|?*' or ord(c)<32 for c in title) or title.rstrip(' .')!=title:
            raise ValueError("Project name cannot be used as a Windows executable name")
        entry=title+".exe"
        command_launcher = "AzureGameLauncher.exe"
        if entry.casefold() == command_launcher.casefold():
            entry = command_launcher
        shutil.copy2(launcher,candidate/entry)
        if entry != command_launcher:
            shutil.copy2(launcher, candidate / command_launcher)
        copied = {}
        examples, skip, catalog = None, (), None
        if filter_examples:
            examples, skip, catalog = select_public_assets(share / "assets_public", game, keep_examples,
                                                            _exportable, progress)
        for name in ["shaders", "assets_public", "licenses"]:
            copy_tree(share / name, candidate / "share/AzureRender" / name, progress, copied,
                      omit=skip if name == "assets_public" else ())
        if catalog:
            path = candidate / "share/AzureRender/assets_public/studiolights/world/catalog.json"
            path.write_text(json.dumps(catalog, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        shutil.copy2(share / "runtime-build.json", candidate / "share/AzureRender/runtime-build.json")
        for name in ("GAME-GUIDE.md", "QUALITY.json"):
            document = project.parent / name
            if document.exists() or document.is_symlink():
                if not document.is_file() or is_reparse(document):
                    raise ValueError(f"Delivery document must be a regular file: {document}")
                shutil.copy2(document, candidate / name)
        resolution = ""
        if (candidate / "QUALITY.json").exists():
            quality = read_json(candidate / "QUALITY.json")
            if not isinstance(quality, dict):
                raise ValueError("Delivery quality must be a JSON object")
            width, height = quality.get("width"), quality.get("height")
            if any(type(value) is not int or not 1 <= value <= 8192 for value in (width, height)):
                raise ValueError("Delivery resolution must contain integer width and height from 1 to 8192")
            resolution = f" --width {width} --height {height}"
        (candidate / "start-game.cmd").write_bytes(b'@echo off\r\ncd /d "%~dp0"\r\n"AzureGameLauncher.exe" %*\r\n')
        launch={"schemaVersion":1,"player":"bin/AzurePlayer.exe","project":"game/project.azureproject","resources":"share/AzureRender"}
        if resolution:
            launch.update(width=width,height=height)
        (candidate/"game-launch.json").write_text(json.dumps(launch,ensure_ascii=False,indent=2)+"\n",encoding="utf-8")
        progress.begin("validate-package")
        validate(candidate / "bin/AzurePlayer.exe", game / "project.azureproject")
        if (game / ".azure").exists():
            shutil.rmtree(game / ".azure")
        progress.begin("index")
        def record(row):
            file, size = row
            return {"path": file.relative_to(candidate).as_posix(), "size": size,
                    "sha256": copied.get(file) or digest(file)}

        snapshot = dict(walk_files(candidate))
        if not copied.keys() <= snapshot.keys():
            raise ValueError("Staged engine resources disappeared during validation")
        files = list(map_files(record, sorted(snapshot.items()), progress))
        manifest = {"format": "AzureGame v1", "schemaVersion": 1, "projectId": config["id"], "name": config["name"],
                    "engine": metadata, "entry": entry, "launcher": command_launcher,
                    "project": "game/project.azureproject", "files": files}
        if examples is not None:
            manifest["publicExamples"] = examples
        (candidate / "game_manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        if test_launch:
            progress.preview = test_start(candidate, manifest, progress)
        progress.begin("verify")
        verify_package(candidate, progress=progress)
        if archive:
            progress.begin("archive")
            write_archive(transaction.zip_temp, candidate, manifest, output.name, progress)
        transaction.commit(progress)
        return manifest


def build_receipt(directory, manifest, archive=False, preview=None):
    receipt = dict(schemaVersion=1, status="passed", projectId=manifest["projectId"], name=manifest["name"],
                   entry=manifest["entry"], files=len(manifest["files"]),
                   bytes=sum(row["size"] for row in manifest["files"]),
                   manifestSha256=digest(directory / "game_manifest.json"))
    if archive:
        package = archive_path(directory)
        receipt["archive"] = dict(bytes=package.stat().st_size, sha256=digest(package))
    if preview:
        receipt["preview"] = preview
    if "publicExamples" in manifest:
        receipt["publicExamples"] = manifest["publicExamples"]
    return receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=pathlib.Path)
    parser.add_argument("--install", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("--replace", action="store_true")
    parser.add_argument("--verify", type=pathlib.Path)
    parser.add_argument("--archive", action="store_true", help="Write or verify the matching sibling ZIP")
    parser.add_argument("--test-launch", action="store_true", help="Run the new native launcher before commit")
    parser.add_argument("--filter-examples", action="store_true", help="Omit unreferenced public example projects")
    parser.add_argument("--keep-example", action="append", default=[], metavar="ROOT",
                        help="Keep an example used by computed paths, relative to assets_public. Repeat as needed")
    parser.add_argument("--cancel-file", type=pathlib.Path, help="Stop before commit if this marker is present")
    parser.add_argument("--events", action="store_true", help="Emit structured stage records for editor clients")
    parser.add_argument("--validation-timeout", type=float, default=DEFAULT_VALIDATION_TIMEOUT_SECONDS,
                        help="Seconds allowed for each Player project check (default: 1800, maximum: 3600)")
    args = parser.parse_args()

    def stage(name):
        if args.events:
            print("[publish] " + json.dumps(dict(schemaVersion=1, stage=name)), flush=True)
        elif not args.verify:
            print("[stage] " + name, flush=True)

    progress = Progress(stage, args.cancel_file)
    try:
        if args.verify:
            if (args.test_launch or args.replace or args.project or args.install or args.output
                    or args.filter_examples or args.keep_example):
                parser.error("--verify checks an existing directory and cannot publish or launch")
            directory = args.verify.resolve()
            progress.begin("verify")
            manifest = verify_package(args.verify, archive=args.archive, progress=progress)
        else:
            if not all([args.project, args.install, args.output]):
                parser.error("--project, --install and --output are required")
            directory = args.output.resolve()
            manifest = build_game(args.project, args.install, args.output, args.replace,
                                  validation_timeout=args.validation_timeout, progress=progress,
                                  archive=args.archive, test_launch=args.test_launch,
                                  filter_examples=args.filter_examples, keep_examples=args.keep_example)
        receipt = build_receipt(directory, manifest, args.archive, progress.preview)
        print(json.dumps(receipt, ensure_ascii=args.events), flush=True)
    except BuildCancelled as error:
        parser.exit(2, f"Game package: {error}\n")
    except (ValueError, OSError, KeyError, TypeError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Game package: {error}\n")


if __name__ == "__main__":
    main()
