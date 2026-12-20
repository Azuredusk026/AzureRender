"""Build a movable Windows game directory from a project and Release install tree."""
from __future__ import annotations
import argparse
import hashlib
import json
import math
import os
import pathlib
import re
import shutil
import subprocess
import tempfile
import time
import uuid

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


def read_json(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (ValueError, OSError) as error:
        raise ValueError(f"Cannot read {path}: {error}") from error


def inside(root, relative):
    path = pathlib.Path(relative)
    if not relative or path.is_absolute() or path.drive or ":" in str(relative):
        raise ValueError(f"Expected a relative package path: {relative}")
    result = (root / path).resolve()
    if not result.is_relative_to(root.resolve()):
        raise ValueError(f"Path escapes its root: {relative}")
    return result


def is_reparse(path):
    return path.is_symlink() or bool(getattr(path.lstat(), "st_file_attributes", 0) & 0x400)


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


def copy_tree(source, destination):
    if source.name in PRIVATE_NAMES:
        raise ValueError(f"Private or generated export boundary: {source}")
    if is_reparse(source):
        raise ValueError(f"Package source must be a regular directory: {source}")
    destination.mkdir(parents=True, exist_ok=True)
    for item in sorted(source.iterdir()):
        if item.name in GENERATED_NAMES or item.name.endswith(".tmp"):
            continue
        if item.name in PRIVATE_NAMES:
            raise ValueError(f"Private or generated export boundary: {item}")
        if is_reparse(item):
            raise ValueError(f"Package source contains a link: {item}")
        target = destination / item.name
        if item.is_dir():
            copy_tree(item, target)
        else:
            if item.suffix == ".azmeta":
                asset = item.with_suffix("")
                if not asset.is_file() or asset.suffix in {".tmp", ".azmeta"}:
                    continue
            shutil.copy2(item, target)


def validate_project(player, project, timeout=DEFAULT_VALIDATION_TIMEOUT_SECONDS):
    timeout = _validated_timeout(timeout)
    result = subprocess.run([str(player), "--project", str(project), "--check-project"],
        cwd=project.parent, capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout)
    if result.returncode:
        raise ValueError("Project validation failed:\n" + result.stdout + result.stderr)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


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


def verify_package(directory):
    directory = pathlib.Path(directory).resolve()
    manifest = read_json(directory / "game_manifest.json")
    if manifest.get("format") != "AzureGame v1" or manifest.get("schemaVersion") != 1:
        raise ValueError("Unsupported game package manifest")
    paths = set()
    for entry in manifest["files"]:
        name = entry["path"]
        if name in paths:
            raise ValueError(f"Duplicate manifest entry: {name}")
        paths.add(name)
        file = inside(directory, name)
        if not file.is_file() or file.stat().st_size != entry["size"] or digest(file) != entry["sha256"]:
            raise ValueError(f"Game package hash mismatch: {name}")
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
    share = directory / "share/AzureRender"
    verify_notices(share, read_json(share / "runtime-build.json"))
    for file in directory.rglob("*"):
        if file.is_file() and file.relative_to(directory).as_posix() not in paths | {"game_manifest.json"}:
            relative = file.relative_to(directory)
            if relative.parts[0] != "captures" and relative.parts[:2] != ("game", ".azure"):
                raise ValueError(f"Unlisted game package file: {relative}")
    return manifest


def _rename_package_directory(source, destination):
    deadline = time.monotonic() + 2.0
    while True:
        try:
            source.rename(destination)
            return
        except OSError as error:
            if os.name != "nt" or getattr(error, "winerror", None) not in (5, 32, 33):
                raise
            # A directory scan can briefly hold an open handle to a descendant.
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise
            time.sleep(min(0.05, remaining))


def build_game(project, install, output, replace=False, validator=None, *, validation_timeout=DEFAULT_VALIDATION_TIMEOUT_SECONDS):
    validation_timeout = _validated_timeout(validation_timeout)
    project, install = pathlib.Path(project).resolve(), pathlib.Path(install).resolve()
    requested_output = pathlib.Path(output).absolute()
    if requested_output.exists() and is_reparse(requested_output):
        raise ValueError("Package output must be a regular directory")
    output = requested_output.resolve()
    for source in [project.parent, install]:
        if output.is_relative_to(source) or source.is_relative_to(output):
            raise ValueError("Package output must be separate from its project and engine inputs")
    config = read_json(project)
    if config.get("schemaVersion") != 1 or not config.get("id") or not config.get("name"):
        raise ValueError("Expected a version 1 game project")
    metadata = read_json(install / "share/AzureRender/runtime-build.json")
    if metadata.get("configuration") != "Release" or metadata.get("architecture") != "x64":
        raise ValueError("Windows game publishing requires a Release x64 install tree")
    if output.exists():
        if not replace or not output.is_dir() or read_json(output / "game_manifest.json").get("format") != "AzureGame v1":
            raise ValueError("Output exists; replacement requires a recognized game package and --replace")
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
    print(f"[stage] Validating project and installed runtime (timeout {validation_timeout:g} s)",flush=True)
    validate(player, project)
    output.parent.mkdir(parents=True, exist_ok=True)
    candidate = pathlib.Path(tempfile.mkdtemp(prefix=f".{output.name}-candidate-", dir=output.parent))
    backup = output.parent / f".{output.name}-backup-{uuid.uuid4().hex}"
    committed = False
    try:
        print("[stage] Copying runtime and project resources",flush=True)
        (candidate / "bin").mkdir()
        shutil.copy2(player, candidate / "bin/AzurePlayer.exe")
        for dll in (install / "bin").glob("*.dll"):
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
        game = candidate / "game"
        game.mkdir()
        for mount, source in zip(mounts, roots):
            copy_tree(source, game / mount["name"])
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
        for name in ["shaders", "assets_public", "licenses"]:
            copy_tree(share / name, candidate / "share/AzureRender" / name)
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
        print(f"[stage] Validating packaged project (timeout {validation_timeout:g} s)",flush=True)
        validate(candidate / "bin/AzurePlayer.exe", game / "project.azureproject")
        if (game / ".azure").exists():
            shutil.rmtree(game / ".azure")
        files = [{"path": file.relative_to(candidate).as_posix(), "size": file.stat().st_size, "sha256": digest(file)}
                 for file in sorted(candidate.rglob("*")) if file.is_file()]
        manifest = {"format": "AzureGame v1", "schemaVersion": 1, "projectId": config["id"], "name": config["name"],
                    "engine": metadata, "entry": entry, "launcher": command_launcher,
                    "project": "game/project.azureproject", "files": files}
        (candidate / "game_manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
        print("[stage] Checking hashes and committing package",flush=True)
        verify_package(candidate)
        if output.exists():
            _rename_package_directory(output, backup)
        try:
            _rename_package_directory(candidate, output)
        except OSError:
            if backup.exists():
                _rename_package_directory(backup, output)
            raise
        committed = True
        if backup.exists():
            shutil.rmtree(backup)
        return manifest
    finally:
        if not committed and candidate.exists():
            shutil.rmtree(candidate)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=pathlib.Path)
    parser.add_argument("--install", type=pathlib.Path)
    parser.add_argument("--output", type=pathlib.Path)
    parser.add_argument("--replace", action="store_true")
    parser.add_argument("--verify", type=pathlib.Path)
    parser.add_argument("--validation-timeout", type=float, default=DEFAULT_VALIDATION_TIMEOUT_SECONDS,
                        help="Seconds allowed for each Player project check (default: 1800, maximum: 3600)")
    args = parser.parse_args()
    try:
        if args.verify:
            manifest = verify_package(args.verify)
        else:
            if not all([args.project, args.install, args.output]):
                parser.error("--project, --install and --output are required")
            manifest = build_game(args.project, args.install, args.output, args.replace, validation_timeout=args.validation_timeout)
        print(json.dumps({"status": "passed", "name": manifest["name"], "files": len(manifest["files"])}, ensure_ascii=False))
    except (ValueError, OSError, subprocess.SubprocessError) as error:
        parser.exit(1, f"Game package: {error}\n")


if __name__ == "__main__":
    main()
