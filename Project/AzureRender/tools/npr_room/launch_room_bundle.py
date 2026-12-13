"""Launch a room from a SHA-256 manifest and an independent writable session."""

import argparse
import hashlib
import json
import os
from pathlib import Path, PureWindowsPath
import re
import shutil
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


def prepare(lock, output):
    lock, output = lock.resolve(strict=True), output.absolute()
    if output.is_symlink() or (output.exists() and output.resolve() != output):
        raise ValueError("Use a dedicated session directory")
    output = output.resolve()
    manifest = json.loads(lock.read_bytes())
    if manifest["schemaVersion"] != 1:
        raise ValueError("Unsupported room bundle manifest")
    roots = {key: Path(value).resolve(strict=True) for key, value in manifest["roots"].items()}
    if any(output.is_relative_to(root) or root.is_relative_to(output) for root in roots.values()):
        raise ValueError("Place the writable session outside the input directories")

    entries = {}
    destinations = set()
    for record in manifest["files"]:
        target = local_path(record["target"])
        key = target.as_posix().casefold()
        if key in destinations or key == RECEIPT:
            raise ValueError(f"Repeated bundle path: {target}")
        destinations.add(key)
        if record["mode"] not in ("copy", "link") or record["mode"] == "link" and not linked_media(target):
            raise ValueError(f"Writable bundle path requires an independent copy: {target}")
        root = roots[record["root"]]
        source = (root / local_path(record["source"])).resolve(strict=True)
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


def launch_command(manifest, output, height, player_sha256=None):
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
    return [
        str(player),
        "--project", str(output / local_path(manifest["project"])),
        "--resource-root", str(output / local_path(manifest["resources"])),
        "--save-root", str(output / local_path(manifest["profile"])),
        "--width", str(width), "--height", str(height),
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("manifest", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--height", type=int, choices=LAYOUTS, default=720)
    parser.add_argument("--player-sha256", help="Verify and run a hash-named sibling of the bundled Player")
    parser.add_argument("--prepare-only", action="store_true")
    args = parser.parse_args()
    specification = json.loads(args.manifest.read_bytes())
    output = (args.output or Path(specification["defaultSession"])).absolute()
    manifest = prepare(args.manifest, output)
    output = output.resolve()
    command = launch_command(manifest, output, args.height, args.player_sha256)
    if not args.prepare_only:
        subprocess.run(command, cwd=output, check=True)


if __name__ == "__main__":
    main()
