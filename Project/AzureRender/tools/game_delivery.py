"""Portable Windows game delivery. The caller owns the candidate until commit."""
from __future__ import annotations

from concurrent.futures import ThreadPoolExecutor
import hashlib
from itertools import islice
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import stat
import subprocess
import tempfile
import time
import uuid
import zipfile


class BuildCancelled(Exception):
    """An acknowledged cancellation before the package commit point."""


class Progress:
    """One writer. A stage starts only when its actual work begins."""

    def __init__(self, report=None, cancel_file=None):
        self.report = report
        self.cancel_file = cancel_file
        self.preview = None
        self._next_poll = 0

    def check(self):
        if self.cancel_file and self.cancel_file.is_file():
            raise BuildCancelled("Publishing cancelled before commit")

    def poll(self):
        # A marker lookup per small file on a network volume can dominate the
        # actual work. Stage boundaries and the commit always check immediately.
        now = time.monotonic()
        if self.cancel_file and now >= self._next_poll:
            self.check()
            self._next_poll = now + 0.05

    def begin(self, stage):
        self.check()
        if self.report:
            self.report(stage)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def map_files(operation, items, progress):
    """Limit both open file handles and pending work. Preserve inventory order."""
    items = iter(items)
    with ThreadPoolExecutor(max_workers=4, thread_name_prefix="publish") as pool:
        while batch := list(islice(items, 32)):
            progress.check()
            if len(batch) < 8:
                yield from map(operation, batch)
            else:
                yield from pool.map(operation, batch)


def walk_files(directory, include=None, stamp=None):
    """Enumerate regular files once. Reject links before traversing a directory."""
    if is_reparse(directory):
        raise ValueError(f"Package contains a link: {directory}")

    def visit(folder):
        with os.scandir(folder) as entries:
            children = sorted(entries, key=lambda entry: entry.name)
        for entry in children:
            info = entry.stat(follow_symlinks=False)
            if (stat.S_ISLNK(info.st_mode) or
                    getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT):
                raise ValueError(f"Package contains a link: {entry.path}")
            if include is not None and not include(Path(entry.path), stat.S_ISDIR(info.st_mode)):
                continue
            if stamp is not None:
                stamp[entry.path] = (info.st_mode, info.st_size, info.st_mtime_ns)
            if stat.S_ISDIR(info.st_mode):
                yield from visit(entry.path)
            elif stat.S_ISREG(info.st_mode):
                yield Path(entry.path), info.st_size
            else:
                raise ValueError(f"Unexpected package file type: {entry.path}")

    yield from visit(directory)


def tree_stamp(directory):
    """Detect new, removed or changed nested files while staging a replacement."""
    stamp = {}
    for _ in walk_files(directory, stamp=stamp):
        pass
    return stamp


def read_json(path):
    try:
        return json.loads(path.read_text(encoding="utf-8"))
    except (ValueError, OSError) as error:
        raise ValueError(f"Cannot read {path}: {error}") from error


def is_reparse(path):
    return path.is_symlink() or bool(getattr(path.lstat(), "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT)


def check_relative(name):
    """Use exactly one spelling for every file in the directory and the ZIP."""
    if (not isinstance(name, str) or not name or "\\" in name or ":" in name or "\0" in name
            or any(part in ("", ".", "..") or part.rstrip(" .") != part for part in name.split("/"))):
        raise ValueError(f"Invalid package path: {name!r}")
    return PurePosixPath(name)


def inventory(manifest):
    if not isinstance(manifest, dict) or not isinstance(manifest.get("files"), list):
        raise ValueError("Expected a game file inventory")
    names = {"game_manifest.json"}
    for entry in manifest["files"]:
        if not isinstance(entry, dict) or type(entry.get("size")) is not int or entry["size"] < 0:
            raise ValueError("Invalid game file inventory entry")
        name = entry.get("path")
        path = check_relative(name)
        key = name.casefold()
        if key in names:
            raise ValueError(f"Duplicate manifest entry: {name}")
        if path.parts[0].casefold() == "captures" or any(
                part.casefold() in {".azure", ".git", "__pycache__"} for part in path.parts):
            raise ValueError(f"Generated file in game inventory: {name}")
        expected = entry.get("sha256")
        if not isinstance(expected, str) or len(expected) != 64 or any(c not in "0123456789abcdef" for c in expected):
            raise ValueError(f"Invalid file digest: {name}")
        names.add(key)
        yield name, entry["size"], expected


def archive_path(directory):
    return directory.with_name(directory.name + ".zip")


def _zip_entries(directory, manifest, top):
    check_relative(top)
    index = directory / "game_manifest.json"
    yield top + "/game_manifest.json", index, index.stat().st_size, digest(index)
    for name, size, expected in inventory(manifest):
        yield top + "/" + name, directory / name, size, expected


def verify_archive(path, directory, manifest, top, progress):
    """Read every member. ZIP integrity alone cannot prove it matches this build."""
    if not path.is_file() or is_reparse(path):
        raise ValueError(f"Missing or linked archive: {path}")
    try:
        with zipfile.ZipFile(path) as archive:
            expected = {name: (size, sha) for name, _, size, sha in _zip_entries(directory, manifest, top)}
            if len(archive.filelist) != len(expected):
                raise ValueError("Archive file count differs from the package")
            for info in archive.infolist():
                progress.poll()
                row = expected.pop(info.filename, None)
                if (not row or info.orig_filename != info.filename or info.file_size != row[0]
                        or stat.S_ISLNK(info.external_attr >> 16)):
                    raise ValueError(f"Unexpected archive entry: {info.filename}")
                with archive.open(info) as stream:
                    if hashlib.file_digest(stream, "sha256").hexdigest() != row[1]:
                        raise ValueError(f"Archive hash mismatch: {info.filename}")
    except (zipfile.BadZipFile, RuntimeError, EOFError) as error:
        raise ValueError(f"Unreadable game archive: {error}") from error


def write_archive(path, directory, manifest, top, progress):
    """Write only inventory files, never transient saves, logs or editor state."""
    with zipfile.ZipFile(path, "x", zipfile.ZIP_DEFLATED, compresslevel=1) as archive:
        for name, source, size, _ in _zip_entries(directory, manifest, top):
            progress.poll()
            with source.open("rb") as src, archive.open(name, "w", force_zip64=size >= 2**30) as dst:
                while data := src.read(1024 * 1024):
                    dst.write(data)
                    progress.poll()
    progress.begin("verify-archive")
    verify_archive(path, directory, manifest, top, progress)


def test_start(directory, manifest, progress):
    """Run the newly staged native launcher with a private profile and read back real frames."""
    entry = manifest["entry"]
    if len(check_relative(entry).parts) != 1 or not entry.lower().endswith(".exe"):
        raise ValueError("A native package entry is required for the startup check")
    frames = 4
    progress.begin("startup")
    environment = {k: v for k, v in os.environ.items() if not k.upper().startswith("AZURERENDER_")}
    # Ensure a development installation cannot supply a missing runtime DLL.
    if os.name == "nt":
        environment["PATH"] = str(Path(os.environ["SystemRoot"]) / "System32")
    with tempfile.TemporaryDirectory(dir=directory.parent, prefix=".launch-") as work:
        work = Path(work)
        shots = work / "frames"
        report = work / "runtime.json"
        command = [directory / entry, "--no-error-dialog", "--save-root", work / "profile",
                   "--capture-frames", str(frames), "--capture-fps", "60", "--capture-dir", shots,
                   "--fixed-frame-step", "--runtime-report", report]
        if "width" not in read_json(directory / "game-launch.json"):
            command.extend(["--width", "960", "--height", "540"])
        result = subprocess.run(command, cwd=work, env=environment, timeout=120)
        progress.check()
        if result.returncode:
            log = directory / "captures/game-startup.log"
            detail = log.read_text(encoding="utf-8", errors="replace")[-1500:] if log.is_file() else ""
            raise ValueError(f"Native game startup failed ({result.returncode})\n{detail}")
        runtime = read_json(report)
        if runtime.get("scriptErrors") or runtime.get("presentationErrors"):
            raise ValueError(f"Game startup errors: {runtime.get('scriptErrors')} {runtime.get('presentationErrors')}")
        capture = read_json(shots / "capture_manifest.json")
        images = sorted(shots.glob("frame_*.png"))
        if (capture.get("capturedFrames") != frames or capture.get("renderedFrames") != frames
                or [p.name for p in images] != [f"frame_{i:06}.png" for i in range(frames)]):
            raise ValueError("Incomplete startup frame readback")
        preview = directory / "captures/publish-preview.png"
        preview.parent.mkdir(exist_ok=True)
        shutil.copyfile(images[-1], preview)
        return {"frames": frames, "width": capture["width"], "height": capture["height"],
                "previewSha256": digest(preview)}


def rename_with_retry(source, destination):
    deadline = time.monotonic() + 2.0
    while True:
        try:
            source.rename(destination)
            return
        except OSError as error:
            remaining = deadline - time.monotonic()
            if os.name != "nt" or getattr(error, "winerror", None) not in {5, 32, 33} or remaining <= 0:
                raise
            time.sleep(min(0.05, remaining))


def identity(path):
    """Return a stable preflight stamp. A link never qualifies for replacement."""
    try:
        info = path.lstat()
    except FileNotFoundError:
        return None
    if is_reparse(path):
        raise ValueError(f"Refusing to replace a link: {path}")
    return info.st_dev, info.st_ino, info.st_size, info.st_mtime_ns


class OutputTransaction:
    """Stage on the same volume. Commit the directory and optional ZIP together."""

    def __init__(self, output, project_id, replace, archive, progress):
        self.output = output
        self.archive = archive_path(output) if archive else None
        self.before = identity(output)
        self.before_archive = identity(self.archive) if archive else None
        self.index = output / "game_manifest.json"
        self.index_hash = None
        self.empty = self.before is not None and output.is_dir() and not any(output.iterdir())
        self.original_tree = None
        if self.before is not None and not self.empty:
            if not replace or not output.is_dir() or not self.index.is_file() or is_reparse(self.index):
                raise ValueError("Output exists; replacement requires a recognized game package and --replace")
            old = read_json(self.index)
            if (not isinstance(old, dict) or old.get("format") != "AzureGame v1"
                    or old.get("schemaVersion") != 1 or old.get("projectId") != project_id):
                raise ValueError("Cannot replace a package from another project")
            self.index_hash = digest(self.index)
            self.original_tree = tree_stamp(output)
        if self.before_archive is not None:
            if self.index_hash is None:
                raise ValueError(f"Existing archive has no matching package: {self.archive}")
            verify_archive(self.archive, output, old, output.name, progress)
        if self.before and not archive and archive_path(output).exists():
            raise ValueError("Existing sibling ZIP: publish both outputs or choose a new folder")
        self.temp = None
        self.zip_temp = None

    def __enter__(self):
        self.output.parent.mkdir(parents=True, exist_ok=True)
        self.temp = Path(tempfile.mkdtemp(prefix=f".{self.output.name}-candidate-", dir=self.output.parent))
        if self.archive:
            self.zip_temp = self.temp.with_name(self.temp.name + ".zip")
        return self

    def commit(self, progress):
        progress.begin("commit")
        if (identity(self.output) != self.before or (self.index_hash and digest(self.index) != self.index_hash)
                or (self.empty and any(self.output.iterdir()))
                or (self.original_tree is not None and tree_stamp(self.output) != self.original_tree)
                or (self.archive and identity(self.archive) != self.before_archive)):
            raise ValueError("Publishing destination changed during build")
        pairs = [(self.temp, self.output)]
        if self.archive:
            pairs.append((self.zip_temp, self.archive))
        backups, installed = [], []
        # Cancellation is acknowledged up to this point, never between the renames.
        progress.check()
        try:
            for _, dest in pairs:
                if dest.exists():
                    backup = dest.with_name(f".{dest.name}-backup-{uuid.uuid4().hex}")
                    rename_with_retry(dest, backup)
                    backups.append((backup, dest))
            for candidate, dest in pairs:
                rename_with_retry(candidate, dest)
                installed.append((dest, candidate))
        except OSError:
            for dest, candidate in reversed(installed):
                rename_with_retry(dest, candidate)
            for backup, dest in reversed(backups):
                rename_with_retry(backup, dest)
            raise
        for backup, _ in backups:
            try:
                if backup.is_dir() and self.empty:
                    backup.rmdir()
                elif backup.is_dir():
                    shutil.rmtree(backup)
                else:
                    backup.unlink()
            except OSError as error:
                print(f"[warning] Previous output retained: {backup} ({error})", flush=True)

    def __exit__(self, *_):
        if self.zip_temp and self.zip_temp.is_file():
            self.zip_temp.unlink()
        if self.temp.exists():
            shutil.rmtree(self.temp)
