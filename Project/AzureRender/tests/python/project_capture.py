"""Execute one generated Player project or read its verified capture from an earlier stage."""
import os
from pathlib import Path
import subprocess
import tempfile

from engine_paths import ROOT
from gpu_capture_prefix import CapturePrefix, digest


def temporary_captures(prefix):
    # Dispatch already provides a task-owned temporary directory.
    root = None if os.getenv("AZURE_DISPATCH_SERIAL") == "1" else ROOT / "build/runs"
    return tempfile.TemporaryDirectory(prefix=prefix, dir=root)


def fixture_files(directory):
    files = {}
    for path in directory.rglob("*"):
        if path.is_file():
            if not path.resolve().is_relative_to(directory):
                raise ValueError("Capture input escaped its project")
            files[path.relative_to(directory).as_posix()] = digest(path)
    return files


def capture_project(prefix: CapturePrefix, prepared: Path, command: list[str], *, timeout=180):
    """Replay only an identical project. Callers still check the log and measure every frame."""
    prepared = prepared.resolve()
    name = prepared.name
    folder = prefix.folder(name, prepared)
    argv = list(command)
    inputs = {}
    if prefix.enabled:
        if Path(argv[0]).resolve() != Path(prefix.args[0]).resolve():
            raise ValueError("Player differs from the capture plan")
        inputs = fixture_files(prepared)
        # Rebuild the command for the original folder. Only paths defined by
        # the capture protocol can change. Every other argument must match.
        for flag in ("--project", "--capture-dir", "--runtime-report"):
            if flag == "--runtime-report" and flag not in argv:
                continue
            if argv.count(flag) != 1:
                raise ValueError("Invalid project capture option: " + flag)
            index = argv.index(flag) + 1
            relative = Path(argv[index]).resolve().relative_to(prepared)
            if flag == "--project" and relative.as_posix() not in inputs:
                raise ValueError("Missing generated project file")
            if flag == "--capture-dir" and relative != Path("frames"):
                raise ValueError("Invalid project capture directory")
            if flag == "--runtime-report" and relative != Path("runtime.json"):
                raise ValueError("Invalid project runtime report")
            argv[index] = str(folder / relative)

    if name in prefix.rows:
        row = prefix.load(name, argv)
        if inputs != row["inputSha256"]:
            raise ValueError("Regenerated project inputs differ: " + name)
        log = (folder / "player.log").read_bytes()
        code = row["exitCode"]
    else:
        startup = None
        if hasattr(subprocess, "STARTUPINFO"):
            startup = subprocess.STARTUPINFO()
            startup.dwFlags |= subprocess.STARTF_USESHOWWINDOW
            startup.wShowWindow = 0
        result = subprocess.run(argv, capture_output=True, timeout=timeout, startupinfo=startup)
        log = result.stdout + result.stderr
        (folder / "player.log").write_bytes(log)
        code = result.returncode

    prefix.collect(name, folder, argv, inputs, code)
    return folder, argv, code, log.decode(errors="replace")
