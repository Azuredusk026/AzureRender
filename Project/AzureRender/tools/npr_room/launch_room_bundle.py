"""Launch a room from a SHA-256 manifest and an independent writable session."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
import stat
import subprocess
import tempfile

if __package__:
    from tools.npr_room.catalog_storage import publish_directory
else:
    from catalog_storage import publish_directory


LAYOUTS = {720: (1280, 720), 800: (1280, 800), 1080: (1920, 1080)}
RECEIPT = ".room-bundle.json"


def sha(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def local_path(text):
    path = PureWindowsPath(text)
    if not path.parts or path.drive or path.root or ".." in path.parts or ":" in text:
        raise ValueError(f"Expected a relative bundle path: {text}")
    return Path(*path.parts)


def linked_media(path):
    parts = path.parts
    return parts[:2] in (("resources", "shaders"), ("resources", "assets_public")) or (
        parts[:2] == ("room", "assets")
        and path.suffix.lower() in {".glb", ".bin", ".png", ".hdr", ".otf", ".ttf", ".wav", ".ogg"}
    )


def resolve_grouped(paths):
    """Resolve shared parent directories once and check every leaf in manifest order."""
    if len(paths) < 256:
        return [path.resolve(strict=True) for path in paths]
    groups = {}
    resolved = [None] * len(paths)
    for index, path in enumerate(paths):
        groups.setdefault(path.parent, []).append((index, path))

    def resolve_group(group):
        directory, records = group
        parent = directory.resolve(strict=True)
        with os.scandir(parent) as entries:
            ordinary = {item.name for item in entries if item.is_file(follow_symlinks=False)
                        and not (getattr(item.stat(follow_symlinks=False), "st_file_attributes", 0)
                                 & stat.FILE_ATTRIBUTE_REPARSE_POINT)}
        for index, path in records:
            resolved[index] = parent / path.name if path.name in ordinary else path.resolve(strict=True)

    with ThreadPoolExecutor(max_workers=4) as pool:
        list(pool.map(resolve_group, groups.items()))
    return resolved


def resolve_sources(paths):
    """Resolve every input strictly, preserving manifest order across bounded I/O batches."""
    if len(paths) >= 256 and os.environ.get("AZURERENDER_PARALLEL_VERIFY") == "1":
        return resolve_grouped(paths)
    def resolve_batch(batch):
        return [path.resolve(strict=True) for path in batch]

    if len(paths) < 256:
        return resolve_batch(paths)
    batches = (paths[i:i + 64] for i in range(0, len(paths), 64))
    with ThreadPoolExecutor(max_workers=4) as pool:
        return [path for batch in pool.map(resolve_batch, batches) for path in batch]


def bundle_manifest(lock):
    """Relocate a paired package without invalidating its pinned source manifest."""
    manifest = json.loads(lock.read_bytes())
    if "paired" not in manifest.get("roots", {}):
        return manifest
    inputs = lock.parent / "inputs"
    if not inputs.is_dir():
        raise ValueError("Missing paired resource root")
    if inputs.resolve() != inputs or inputs.is_symlink():
        raise ValueError("Redirected paired resource root")
    manifest["roots"]["paired"] = str(inputs)
    manifest["defaultSession"] = str(lock.parent / "session")
    return manifest


def prepare(lock, output):
    lock, output = lock.resolve(strict=True), output.absolute()
    if output.is_symlink() or (output.exists() and output.resolve() != output):
        raise ValueError("Use a dedicated session directory")
    output = output.resolve()
    manifest = bundle_manifest(lock)
    if manifest["schemaVersion"] != 1:
        raise ValueError("Unsupported room bundle manifest")
    roots = {key: Path(value).resolve(strict=True) for key, value in manifest["roots"].items()}
    if any(output.is_relative_to(root) or root.is_relative_to(output) for root in roots.values()):
        raise ValueError("Place the writable session outside the input directories")

    sources = resolve_sources([roots[item["root"]] / local_path(item["source"]) for item in manifest["files"]])
    entries = {}
    destinations = set()
    for record, source in zip(manifest["files"], sources, strict=True):
        target = local_path(record["target"])
        key = target.as_posix().casefold()
        if key in destinations or key == RECEIPT:
            raise ValueError(f"Repeated bundle path: {target}")
        destinations.add(key)
        if record["mode"] not in ("copy", "link") or record["mode"] == "link" and not linked_media(target):
            raise ValueError(f"Writable bundle path requires an independent copy: {target}")
        root = roots[record["root"]]
        if not source.is_relative_to(root):
            raise ValueError(f"Source path escapes its bundle root: {record['source']}")
        entries[target] = (source, record["sha256"], record["mode"])

    program = local_path(manifest["player"])
    project = local_path(manifest["project"])
    for required in (program, project):
        if required not in entries or entries[required][2] != "copy":
            raise ValueError(f"Missing independent launch file: {required}")
    settings = {"manifestSHA256": sha(lock)}
    if output.exists():
        if json.loads((output / RECEIPT).read_bytes()) != settings:
            raise ValueError("The writable session belongs to a different room bundle")
        for required in (program, project):
            if sha(output / required) != entries[required][1]:
                raise ValueError(f"Bundle launch file differs from the manifest: {required}")
        return manifest

    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".room-assembly-", dir=output.parent) as scratch:
        staged = Path(scratch) / "session"
        for relative, (source, expected, mode) in entries.items():
            if sha(source) != expected:
                raise ValueError(f"Input failed SHA-256 verification: {source}")
            destination = staged / relative
            destination.parent.mkdir(parents=True, exist_ok=True)
            if mode == "link":
                os.link(source, destination)
            else:
                shutil.copyfile(source, destination)
        (staged / RECEIPT).write_text(json.dumps(settings) + "\n", encoding="utf-8")
        publish_directory(staged, output)
    return manifest


def selected_project(manifest, output, lock_digest):
    relative = local_path(manifest["project"])
    original = output / relative
    if lock_digest is None:
        return original
    if not re.fullmatch("[0-9a-fA-F]{64}", lock_digest) or len(relative.parts) < 2:
        raise ValueError("Expected a project lock SHA-256 and a project subdirectory")
    folder = original.parent.with_name(f"{original.parent.name}-{lock_digest.lower()}")
    index = folder / ".project-lock.json"
    resolved_folder = folder.resolve()
    if resolved_folder != folder.absolute() or index.is_symlink() or not index.is_file():
        raise ValueError("Project lock missing or changed")
    raw = index.read_bytes()
    if hashlib.sha256(raw).hexdigest() != lock_digest.lower():
        raise ValueError("Project lock missing or changed")
    data = json.loads(raw)
    receipt = json.loads((output / RECEIPT).read_bytes())
    if data["schemaVersion"] != 1 or data["manifestSHA256"] != receipt["manifestSHA256"]:
        raise ValueError("Project lock belongs to a different bundle")
    project = folder / original.name
    if project.is_symlink() or sha(project) != data["projectSHA256"] or sha(original) != data["projectSHA256"]:
        raise ValueError("Project entry changed")
    def verify(batch):
        for name, digest in batch:
            path = folder / local_path(name)
            if not path.resolve().is_relative_to(resolved_folder) or not path.is_file() or sha(path) != digest:
                raise ValueError(f"Project file missing or changed: {name}")

    entries = list(data["files"].items())
    if len(entries) >= 256 and os.environ.get("AZURERENDER_PARALLEL_VERIFY") == "1":
        with ThreadPoolExecutor(max_workers=6) as pool:
            list(pool.map(verify, (entries[i:i + 32] for i in range(0, len(entries), 32))))
    else:
        verify(entries)
    return project


def launch_command(manifest, output, height, player_sha256=None, project_lock_sha256=None,
                   *, default_save_session=None):
    width, height = LAYOUTS[height]
    player = output / local_path(manifest["player"])
    if player_sha256 is not None:
        if not re.fullmatch("[0-9a-fA-F]{64}", player_sha256):
            raise ValueError("Expected a Player SHA-256 digest")
        digest = player_sha256.lower()
        player = player.with_name(f"{player.stem}-{digest}{player.suffix}")
        if (player.is_symlink() or not player.is_file()
                or player.resolve().parent != player.parent.resolve() or sha(player) != digest):
            raise ValueError("Side-by-side Player missing or changed")
    project = selected_project(manifest, output, project_lock_sha256)
    profile = output / local_path(manifest["profile"])
    if default_save_session is not None:
        previous = default_save_session.absolute()
        profile = previous / local_path(manifest["profile"])
        original = previous / local_path(manifest["project"])
        if (output.resolve() != Path(manifest["defaultSession"]).resolve()
                or not (previous / RECEIPT).is_file()
                or not profile.is_dir() or profile.resolve() != profile
                or original.resolve() != original or sha(original) != sha(project)):
            raise ValueError("Expected an existing save session for the same project")
    return [
        str(player),
        "--project", str(project),
        "--resource-root", str(output / local_path(manifest["resources"])),
        "--save-root", str(profile),
        "--width", str(width), "--height", str(height),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--default-save-session", type=Path,
                        help="Reuse an existing project profile only when launching without --output")
    parser.add_argument("--height", type=int, choices=LAYOUTS, default=720)
    parser.add_argument("--player-sha256", help="Verify and run a hash-named sibling of the bundled Player")
    parser.add_argument("--project-lock-sha256", help="Verify the local project variant and its changed files")
    parser.add_argument("--pipeline-seed", type=Path, help="Optional local first-use pipeline policy")
    parser.add_argument("--pipeline-seed-sha256", help="Pinned SHA-256 of the pipeline policy")
    parser.add_argument("--validation-endpoint", type=Path,
                        help="Record a local validation endpoint for an isolated test session")
    parser.add_argument("--prepare-only", action="store_true")
    args = parser.parse_args()
    specification = bundle_manifest(args.manifest.resolve(strict=True))
    output = (args.output or Path(specification["defaultSession"])).absolute()
    if args.validation_endpoint:
        if not args.output or output.resolve() == Path(specification["defaultSession"]).resolve():
            parser.error("Validation requires an independent --output session")
        if not os.environ.get("AZURE_STARTUP_TOKEN"):
            parser.error("Missing AZURE_STARTUP_TOKEN")
    manifest = prepare(args.manifest, output)
    output = output.resolve()
    command = launch_command(manifest, output, args.height, args.player_sha256, args.project_lock_sha256,
                             default_save_session=None if args.output else args.default_save_session)
    if not args.prepare_only:
        if args.validation_endpoint:
            command.extend(["--validation-token-env", "AZURE_STARTUP_TOKEN",
                            "--validation-endpoint", str(args.validation_endpoint.absolute())])
        if args.pipeline_seed:
            if __package__:
                from .pipeline_seed import try_install
            else:
                from pipeline_seed import try_install
            status, detail = try_install(args.pipeline_seed.absolute(), args.pipeline_seed_sha256,
                                         Path(command[0]), Path(command[2]), Path(command[4]) / "shaders",
                                         manifest=args.manifest)
            print(f"Pipeline seed: {status} ({detail})", flush=True)
        subprocess.run(command, cwd=output, check=True)


if __name__ == "__main__":
    main()
