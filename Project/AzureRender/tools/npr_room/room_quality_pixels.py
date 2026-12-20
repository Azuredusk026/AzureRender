"""Recheck paired offscreen room captures without ignoring any display pixel."""

import argparse
import json
import re
from pathlib import Path

import numpy as np
from PIL import Image

from .room_graphics_live import check_sync_log, sha
from .room_graphics_restart import strict_json
from .room_parity_audit import checked, require


REGIONS = {
    "all": (0, 0, 1280, 720), "face_glasses": (628, 210, 786, 350),
    "hair_ears": (614, 75, 896, 217), "chest_sleeve": (630, 366, 895, 705),
    "lamp": (60, 75, 238, 245), "books": (80, 333, 280, 500),
    "chair": (936, 168, 1074, 565), "cup": (147, 487, 260, 611),
    "desk_keyboard": (0, 574, 568, 720),
}
FRAMES = 9
LIGHTING = "render.msaaSharedLighting"


def read(path):
    return strict_json(path.read_bytes())


def equivalent(left, right):
    """Keep booleans, integer codes and decimal values distinct."""
    return json.dumps(left, sort_keys=True, allow_nan=False) == json.dumps(right, sort_keys=True, allow_nan=False)


def summarize(delta):
    """Signed RGB difference in display code points, before any reduction."""
    error = np.abs(delta)
    peak = error.max(axis=2)
    y, x = np.unravel_index(peak.argmax(), peak.shape)
    return dict(pixels=int(peak.size), changed=int(np.count_nonzero(peak)),
                mae=float(error.mean()), rmse=float(np.sqrt(np.mean(np.square(delta, dtype=np.float64)))),
                p99=int(np.quantile(peak, .99, method="higher")), p999=int(np.quantile(peak, .999, method="higher")),
                over4=int(np.count_nonzero(peak > 4)), over16=int(np.count_nonzero(peak > 16)),
                max=int(peak.max()), peak=[int(x), int(y)])


def frame(path, digest):
    checked(path, digest)
    with Image.open(path) as image:
        require(image.format == "PNG" and image.mode in ("RGB", "RGBA")
                and image.size == (1280, 720) and image.n_frames == 1, "Unexpected captured image")
        return np.asarray(image.convert("RGBA"), dtype=np.int16)


def compare_frames(a, b, exact):
    """Compare all frames and count changes of the error between adjacent simulated times."""
    rows = []
    previous = None
    for index, (da, db) in enumerate(zip(a["images"], b["images"], strict=True)):
        name = f"frame_{index:06d}.png"
        left, right = frame(a["folder"] / name, da), frame(b["folder"] / name, db)
        require(np.array_equal(left[:, :, 3], right[:, :, 3]), f"Alpha mismatch in {name}")
        delta = right[:, :, :3] - left[:, :, :3]
        regions = {key: summarize(delta[y:v, x:u]) for key, (x, y, u, v) in REGIONS.items()}
        if exact:
            require(da == db and regions["all"]["changed"] == 0, f"Expected identical capture in {name}")
        temporal = None if previous is None else summarize(delta - previous)
        rows.append(dict(frame=name, sha256=[da, db], metrics=regions, temporalError=temporal))
        previous = delta
    require(len(rows) == FRAMES, "Incomplete capture")
    return rows


def verify_frame_state(manifest, samples, scale):
    match = {"width": 1280, "height": 720, "fps": 60, "capturedFrames": FRAMES, "renderedFrames": FRAMES,
             "viewFogMatch": "matched", "hudEnabled": False, "qaIsolation": "beauty", "qaCamera": "none",
             "qaLight": "current", "qaAnimation": False, "sceneRenderWidth": (1280 * scale + 50) // 100,
             "sceneRenderHeight": (720 * scale + 50) // 100, "rasterizationSamples": samples,
             "snapshotRasterizationSamples": samples, "outlineMaskSamples": samples}
    for key, value in match.items():
        require(equivalent(manifest.get(key), value), f"Unexpected capture field {key}")
    require(manifest["sceneAttachmentFormats"] in ([97, 129, 37], [97, 130, 37])
            and not manifest["multisampleFallback"], "Missing stencil or fallback")
    return {key: manifest[key] for key in ("gpu", "qaStateHash", "sceneAttachmentFormats", "cameraProjection",
                                            "cameraNear", "cameraFar", "shadowDistance", "antiAliasing")}


def verify_isolation(folder, trial):
    require(trial["mode"] == "sync" and trial["sync"] is True and trial["frames"] == FRAMES
            and trial["code"] == 0 and trial["sharedCacheUnchanged"] is True, "Expected isolated validation run")
    cache = read(folder / "cache-check.json")
    require(cache["before"] == cache["after"], "Shared cache changed")
    process = read(folder / "processes.json")
    pid = process["pid"]
    watch = process["watch"]
    require(type(pid) is int and pid > 0 and any(ids == [pid] for _, ids in watch)
            and all(ids in ([], [pid]) for _, ids in watch), "Expected one observed room process")
    log = (folder / "player.log").read_bytes()
    check_sync_log(log)
    require(b"Allocator after unload: buffers=0 images=0" in log
            and not any(token in log for token in (b"Validation Error", b"VUID-", b"SYNC-HAZARD",
                                                    b"[warning][game-ui]", b"[error]")), "GPU or runtime error")
    return {int(n) for n in re.findall(rb"MSAA shared lighting pipelines ready: samples=(\d+)", log)}


def verify_lighting(report, enabled, samples):
    eligible = enabled and samples > 1
    reason = "" if eligible else "no-multisampling" if enabled else "disabled"
    require(equivalent(report["sharedLighting"], dict(requested=enabled, eligible=eligible, available=True,
                                                      reason=reason)), "Shared lighting decision mismatch")
    require(report["settings"][LIGHTING]["value"] is enabled and not report["fallback"]
            and all(type(report[key]) is int for key in ("actualSamples", "requestedSamples"))
            and report["actualSamples"] == report["requestedSamples"] == samples, "Unexpected sample path")
    return {k: v for k, v in report["settings"].items() if k != LIGHTING}


def trial(folder, enabled):
    """Use only fixed child names under the trial root. Stored commands are data."""
    root = folder.parent.parent
    require(folder.parent.name == "tests" and folder.resolve(strict=True) == folder, "Expected a local trial")
    summary = read(folder / "summary.json")
    launch = read(folder / "launch.json")
    stage = read(root / "stage.json")
    for key, name in (("launch", "launch.json"), ("runtime", "runtime.json"), ("timing", "timing.json"),
                      ("timestamps", "timing.passes.jsonl"), ("csv", "timing.csv")):
        checked(folder / name, summary[key])
    for key, name in (("actions", "actions.json"), ("command", "command.json"), ("log", "player.log")):
        checked(folder / name, launch[key])
    require(launch["player"] == stage["player"] and launch["installed"] == stage["installation"]
            and launch["inputs"] == stage["inputs"] and launch["label"] == folder.name
            and launch["policy"] == ("pixel" if enabled else "baseline"), "Unexpected stage or role")
    host = root / "host"
    project = root / "room/p"
    binary = host / "runtime/bin/AzurePlayer.exe"
    checked(binary, stage["player"])
    checked(host / "installed.json", stage["installation"])
    checked(host / "handoff.json", stage["host"])
    checked(root / "inputs.json", stage["inputs"])
    checked(project / "project.azureproject", stage["boot"])
    checked(project / "assets/room.azurelevel", read(root / "inputs.json")["assets/room.azurelevel"])
    pipelines = verify_isolation(folder, launch)
    require(equivalent(read(folder / "actions.json"), dict(schemaVersion=1, actions=[
        dict(frame=i + 1, action="key", key=292, down=i == 0) for i in range(2)])), "Wrong replay")

    save = folder / "save"
    slot = save / ("project-" + stage["token"].encode().hex()) / "save-room-graphics-options.json"
    before = read(folder / "before.json")
    checked(slot, summary["slot"])
    require(before["sha256"] == summary["slot"] and before["modifiedNs"] == slot.stat().st_mtime_ns
            and equivalent(before["data"], read(slot)), "Save slot changed during capture")
    version, tier, scale = before["data"]["payload"]
    require(equivalent(before["data"], dict(schemaVersion=1, payload=[version, tier, scale]))
            and all(type(v) is int for v in (version, tier, scale)) and version == 1 and tier in (0, 1, 2)
            and 35 <= scale <= 100 and launch["profile"] == f"{tier}-{scale}", "Wrong profile")
    settings = read(folder / "engine-settings.json")
    require(equivalent(settings, {"schemaVersion": 1, "values": {"render.qualityTier": tier}}),
            "Unexpected individual overrides in settings")
    overrides = launch["overrides"]
    require(overrides in ([], ["render.msaaSamples=2"]), "Unsupported override")
    samples = 2 if overrides and tier else 2 ** tier
    require(pipelines == ({samples} if enabled and samples > 1 else set()), "Unexpected shared pipeline")
    flags = ([f"{LIGHTING}=true"] if enabled else []) + overrides
    frames = folder / "frames"
    expected = [binary, "--project", project / "project.azureproject", "--resource-root", host / "resources",
                "--save-root", save, "--width", 1280, "--height", 720, "--headless", "--fixed-frame-step",
                "--capture-fps", 60, "--project-settings", folder / "engine-settings.json",
                "--game-actions", folder / "actions.json", "--runtime-report", folder / "runtime.json",
                "--capture-dir", frames, "--capture-frames", FRAMES, "--gpu-pass-timing",
                "--gpu-timing-output", folder / "timing.json"]
    for setting in flags:
        expected.extend(["--set", setting])
    require(read(folder / "command.json") == list(map(str, expected)), "Unexpected launch argument")
    runtime = read(folder / "runtime.json")
    require(runtime["scene"] == "room" and len(runtime["nodes"]) == 616 and runtime["activeScripts"] == 8
            and not runtime["scriptErrors"] and not runtime["presentationErrors"]
            and runtime["replayedActions"] == 2, "Wrong scene or replay error")
    render = runtime["renderQuality"]
    require(type(render["tier"]) is int and render["tier"] == tier and render["source"] == "project"
            and render["antiAliasing"] == (4 if tier else 1)
            and equivalent(render, summary["render"]) and equivalent(runtime["mainLightShadow"], summary["shadow"])
            and equivalent(runtime["sceneUpscaling"], summary["upscale"])
            and summary["shadow"]["quality"] == tier and summary["upscale"]["scalePercent"] == scale,
            "Runtime summary mismatch")
    others = verify_lighting(render, enabled, samples)
    state = verify_frame_state(read(frames / "capture_manifest.json"), samples, scale)
    require(sorted(f.name for f in frames.glob("*.png")) == [f"frame_{i:06d}.png" for i in range(FRAMES)]
            and len(summary["images"]) == FRAMES, "Wrong number of frames")
    inputs = dict(stage=sha(root / "stage.json"), player=launch["player"], inputs=launch["inputs"], slot=summary["slot"],
                  actions=launch["actions"], env=launch["env"], device=launch["pre"].split(", ")[:2],
                  state=state, overrides=overrides, settings=others, shadow=summary["shadow"], upscale=summary["upscale"],
                  mainBytes=render["mainMultisampleAllocatedBytes"], snapshotBytes=summary["snapshotBytes"], samples=samples)
    return dict(folder=frames, images=summary["images"], inputs=inputs, digest=sha(folder / "summary.json"))


def audit(baseline, shared):
    require(baseline.parent == shared.parent and baseline != shared, "Expected two trials in one run")
    left, right = trial(baseline, False), trial(shared, True)
    require(equivalent(left["inputs"], right["inputs"]), "Uncontrolled input or rendering difference")
    unchanged = left["inputs"]["samples"] == 1
    return dict(baseline=baseline.name, shared=shared.name, exactRequired=unchanged,
                sources=[left["digest"], right["digest"]], controls=left["inputs"], regions=REGIONS,
                pairs=compare_frames(left, right, unchanged))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("shared", type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.baseline.absolute(), args.shared.absolute()), sort_keys=True, allow_nan=False))
