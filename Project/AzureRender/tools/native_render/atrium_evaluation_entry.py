"""Checked local entry for a materialized interactive evaluation."""
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import math
import os
from pathlib import Path, PurePosixPath
import subprocess
import sys
import tempfile


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def valid_key(key):
    path = PurePosixPath(key)
    return (not path.is_absolute() and str(path) == key and "\\" not in key
            and ":" not in key and path.parts and path.parts[0] in {"bin", "project", "neutral", "share"}
            and len(path.parts) >= 2 and all(part not in {"", ".", ".."}
            and part == part.rstrip(". ") for part in path.parts))


def project_mounts(root, create=False):
    """The player resolves every declared mount, including empty asset groups."""
    folder = root.resolve(strict=True) / "project"
    if folder.resolve(strict=True) != folder:
        raise ValueError("Invalid project root")
    source = folder / "neutral.azureproject"
    project = json.loads(source.read_text(encoding="utf-8-sig"))
    paths = []
    for mount in project["mounts"]:
        name = mount["path"]
        path = folder / name
        if not valid_key("project/" + name) or path.resolve() != path:
            raise ValueError(f"Invalid mount path {name}")
        paths.append(path)
    for path in paths:
        if create:
            path.mkdir(parents=True, exist_ok=True)
        if not path.is_dir():
            raise ValueError(f"Missing project mount {path.name}")


def validate_files(root, manifest):
    root = root.resolve(strict=True)
    files = manifest["files"]
    required = {"neutral/launch.py", "neutral/Launch-Atrium.cmd", "bin/AzurePlayer.exe",
                "neutral/evaluation.json", "project/neutral.azureproject",
                "project/neutral/playable.azurelevel"}
    if (manifest["schemaVersion"] != 1 or not required.issubset(files)
            or len({name.casefold() for name in files}) != len(files)):
        raise ValueError("Incomplete or ambiguous launch manifest")
    def check(pair):
        key, expected = pair
        if not valid_key(key):
            raise ValueError(f"Invalid input name {key}")
        path = (root / key).resolve(strict=True)
        if not path.is_relative_to(root) or not path.is_file() or digest(path) != expected:
            raise ValueError(f"Invalid evaluation input {key}")

    # Wait for every digest before the player can open the project. A small
    # pool overlaps file opens on cold volumes without unbounded I/O.
    with ThreadPoolExecutor(max_workers=6) as pool:
        for _ in pool.map(check, files.items()):
            pass
    project_mounts(root)


# Launch only switches tested by the local evaluation protocol. Texture filters
# and ray diagnostics from an unrelated parent shell must not leak into play.
TUNING = {
    "AZURERENDER_PROJECTED_GRID": ("packed",),
    "AZURERENDER_PROJECTED_SEED": ("42",),
    "AZURERENDER_SCREEN_OCCLUSION": ("balanced", "fine"),
    "AZURERENDER_GLTF_IMAGE_JOBS": ("1",),
    "AZURERENDER_LEVEL_PIXEL_JOBS": ("1",),
}
BLOOM_SETTINGS = ("render.bloomPyramidLevels=6", "render.bloomSpread=0.41", "render.bloomScattering=true")


def measured_switches(inputs):
    if not isinstance(inputs, dict):
        raise ValueError("Invalid measurement inputs")
    options = inputs.get("tuning", {})
    if not isinstance(options, dict) or any(value not in TUNING.get(key, ()) for key, value in options.items()):
        raise ValueError("Unsupported evaluation option")
    use = dict(options)
    history = inputs.get("history", "off")
    if history not in ("off", "fixed"):
        raise ValueError("Unsupported evaluation history")
    if history == "fixed":
        use["AZURERENDER_PROJECTED_TEMPORAL"] = "1"
    overrides = inputs.get("displaySettings", [])
    if not isinstance(overrides, list) or tuple(overrides) not in ((), BLOOM_SETTINGS):
        raise ValueError("Unsupported display settings")
    return use, tuple(overrides)


def environment(bin_dir, tmp, centering, parent, capacity=0, inputs=None):
    if centering not in {"0", "1", "quadratic"}:
        raise ValueError("Unrecognized temporal reconstruction")
    if type(capacity) is not int or not 0 <= capacity <= 16384:
        raise ValueError("Invalid indexed material reserve")
    # Diagnostic settings are process-local and never inherited from a test run.
    excluded = {"AZURE_RENDER_POSE_TRACE", "AZURERENDER_PIPELINE_CHECKPOINTS",
                "AZURERENDER_CAPTURE_WRITERS", "AZURE_EXPERIMENT_LEVEL", "AZURE_EXPERIMENT_PACK",
                "AZURERENDER_INDEXED_MATERIAL_RESERVE", "AZURE_LOCAL_STOP_AT"}
    excluded.update(TUNING)
    excluded.update({"AZURERENDER_PROJECTED_TEMPORAL", "AZURERENDER_PROJECTED_PATTERN"})
    env = {key: value for key, value in parent.items() if key.upper() not in excluded}
    env.update(measured_switches({} if inputs is None else inputs)[0])
    env.update(AZURERENDER_RESOURCE_ROOT=str(bin_dir), VK_LOADER_DRIVERS_SELECT="*nv-vk64*",
               PATH=str(bin_dir)+os.pathsep+env["PATH"], TEMP=str(tmp), TMP=str(tmp),
               AZURERENDER_PARALLEL_SCENE_PREPARATION="1", AZURERENDER_PARALLEL_MATERIAL_PIPELINES="1",
               AZURERENDER_INDEX_WINDOW="1", AZURERENDER_DECODE_WINDOW="1", AZURERENDER_REFRESH_WINDOW="1",
               AZURERENDER_SCENE_IMAGE_CACHE_MIB="256", AZURERENDER_TEMPORAL_CENTERING=centering)
    if capacity:
        env["AZURERENDER_INDEXED_MATERIAL_RESERVE"] = str(capacity)
    return env


def arguments(root, session, check, inputs=None):
    cmd = [str(root / "bin/AzurePlayer.exe"), "--project", str(root / "project/neutral.azureproject"),
           "--resource-root", str(root / "neutral"), "--save-root", str(session / "profile"),
           "--width", "1920", "--height", "1080", "--set", "runtime.maxFrameRate=60",
           "--disable-parallel-recording"]
    for value in measured_switches({} if inputs is None else inputs)[1]:
        cmd.extend(["--set", value])
    if check:
        cmd.extend(["--headless", "--fixed-frame-step", "--capture-fps", "60", "--game-actions",
                    str(session / "focus.json"), "--smoke-frames", "36",
                    "--runtime-report", str(session / "runtime.json")])
    return cmd


def check_state(report, frames):
    rows = report["routeFrames"]
    if len(rows) != frames or report["presentationErrors"] or report["scriptErrors"]:
        raise ValueError("Incomplete playback or runtime error")
    for number, row in enumerate(rows, 1):
        if row["frame"] != number:
            raise ValueError("Invalid frame order")
        if row["loadError"] or row["presentationErrors"] or row["scriptErrors"]:
            raise ValueError("Frame failed")
        hero, = [a for a in row["animations"] if a["node"] == "hero"]
        joints = hero["springBones"]["joints"]
        if len({x["chain"] for x in joints}) != 15:
            raise ValueError("Missing character chains")
        if (len(row["camera"]) != 3 or not all(math.isfinite(x) for x in row["camera"])
                or not all(math.isfinite(x["displacement"]) for x in joints)):
            raise ValueError("Invalid character or camera state")


def main():
    root = Path(__file__).resolve().parent.parent
    check = sys.argv[1:] == ["--headless-check"]
    if sys.argv[1:] and not check:
        raise SystemExit("Launch-Atrium.cmd [--headless-check]")
    if os.environ.get("AZURERENDER_REQUIRE_HEADLESS") == "1" and not check:
        raise RuntimeError("Headless check argument missing")
    validate_files(root, json.loads((root / "neutral/launch-files.json").read_bytes()))
    settings = json.loads((root / "neutral/evaluation.json").read_bytes())
    sessions = root / "neutral/sessions"
    sessions.mkdir(exist_ok=True)
    if not sessions.resolve().is_relative_to(root):
        raise ValueError("Session directory outside evaluation")
    session = Path(tempfile.mkdtemp(prefix="headless-" if check else "play-", dir=sessions))
    tmp = session / "tmp"
    tmp.mkdir()
    capacity = settings["inputs"].get("capacity", 0)
    env = environment(root / "bin", tmp, settings["centering"], os.environ, capacity, settings["inputs"])
    cmd = arguments(root, session, check, settings["inputs"])
    if check:
        focus = dict(schemaVersion=1, actions=[dict(frame=0, action="focus", focused=True)])
        (session / "focus.json").write_text(json.dumps(focus), encoding="utf-8")
    else:
        print("WASD | Shift | Mouse | Wheel | R reload | Esc release | Alt+F4 exit", flush=True)
    print(session, flush=True)
    log_path = session / "player.log"
    with log_path.open("xb") as stream:
        subprocess.run(cmd, cwd=session, env=env, stdout=stream, stderr=subprocess.STDOUT,
                       timeout=104 if check else None, check=True)
    if check:
        log = log_path.read_text(encoding="utf-8", errors="replace")
        if ("Rendered frames: 36" not in log or "Allocator after unload: buffers=0 images=0" not in log
                or "VUID-" in log):
            raise RuntimeError(f"Launch validation failed in {log_path}")
        if capacity and f"Indexed material capacity: {capacity}\n" not in log:
            raise RuntimeError("Material capacity differs from the measured run")
        check_state(json.loads((session / "runtime.json").read_bytes()), 36)
        print("Verified 36 frames, 15 chains and clean unload.", flush=True)


if __name__ == "__main__":
    main()
