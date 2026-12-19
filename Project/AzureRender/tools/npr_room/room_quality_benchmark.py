"""Audit fixed-step Room trials and compare native-resolution sampling in isolation."""

import argparse
import csv
import json
import math
import re
from pathlib import Path
from statistics import median

from .room_graphics_restart import strict_json
from .room_parity_audit import checked, require


def distribution(values):
    require(values and all(type(v) in (float, int) and math.isfinite(v) and v >= 0 for v in values),
            "Invalid measurement")
    ordered = sorted(values)
    return dict(median=median(ordered), p95=ordered[math.ceil(len(ordered) * .95) - 1], maximum=ordered[-1])


def require_count(rows, count):
    require(len(rows) == count, "Incomplete frame sequence")
    for expected, row in enumerate(rows, 1):
        require(type(row["frame"]) in (int, str) and str(row["frame"]) == str(expected), "Frame order mismatch")


def measure(timing, runtime, gpu_rows, passes, discard):
    """Return per-trial milliseconds. Pass medians are never added together."""
    count = timing["samples"]
    require(type(count) is int and type(discard) is int and 0 <= discard < count, "Invalid warm-up")
    require_count(gpu_rows, count)
    require_count(passes, count)
    cpu = timing["cpuFrame"]
    pacing = timing["framePacing"]
    require(pacing["maximumRate"] == 0 and pacing["presentMode"] == "OFFSCREEN"
            and not pacing["vsync"] and pacing["waitFrames"] == 0, "Paced or windowed measurement")
    require(cpu["sampleOffsetFrame"] == 0 and cpu["completedFrames"] == count
            and cpu["physicsStepCounts"] == [0] + [1] * (count - 1)
            and len(cpu["physicsSamplesMs"]) == count - 1, "Incomplete fixed-step samples")
    require(runtime["renderer"] == "character" and runtime["scene"] == "room"
            and runtime["fixedSteps"] == count - 1 and runtime["activeScripts"] == 8
            and runtime["replayedActions"] == 2 and runtime["replayDelayedFrames"] == 0
            and not runtime["scriptErrors"] and not runtime["presentationErrors"], "Mismatched workload")
    scale, quality = runtime["sceneUpscaling"], runtime["renderQuality"]
    require(scale["path"] == "native" and scale["scalePercent"] == 100 and scale["submittedFrames"] == count
            and (timing["width"], timing["height"]) == (timing["sceneWidth"], timing["sceneHeight"])
            and timing["viewFogMatch"] == "matched", "Expected native, fog-matched output")
    samples = quality["actualSamples"]
    require(type(samples) is int and samples in (1, 2, 4)
            and samples == quality["requestedSamples"] == timing["snapshotRasterizationSamples"]
            and not quality["fallback"] and quality["antiAliasing"] == (0 if samples == 1 else 4),
            "Unexpected sampling or fallback")
    sizes = [quality["mainMultisampleAllocatedBytes"], timing["snapshotMultisampleAllocatedBytes"]]
    require(all(type(value) is int and value >= 0 and bool(value) == (samples > 1) for value in sizes),
            "Multisample attachment accounting mismatch")
    require(len({r["renderPath"] for r in gpu_rows}) == 1, "Render path changed")
    values = {}
    for key in ("frameMs", "shadowMs", "sceneMs", "postProcessMs"):
        values[key] = [float(r[key]) for r in gpu_rows]
    for key in ("totalSamplesMs", "workSamplesMs", "waitSamplesMs"):
        values[key] = cpu[key]
    require(all(len(rows) == count for rows in values.values()), "Truncated CPU or GPU timing")
    for frame, row in enumerate(passes):
        names = {}
        for item in row["passes"]:
            require(item["available"] is True and item["name"] not in names, "Missing or duplicate GPU timestamp")
            duration = item["milliseconds"]
            require(type(duration) in (int, float) and math.isfinite(duration) and duration >= 0, "Invalid pass time")
            names[item["name"]] = duration
        # The frame graph writes a bottom-of-pipe timestamp here even without readback.
        require("capture" in names, "Missing frame-end timestamp")
        values.setdefault("frameEndMarkerMs", []).append(names["capture"])
        for key in ("character-main", "character-opaque-depth"):
            require(key in names, "Missing character pass")
            values.setdefault(key, []).append(names[key])
        for key in ("character-opaque-resolve", "main-multisample-resolve"):
            require((key in names) == (samples > 1), "Resolve count mismatch")
            values.setdefault(key, []).append(names.get(key, 0.))
        require(abs(values["frameMs"][frame] - sum(values[k][frame] for k in ("shadowMs", "sceneMs", "postProcessMs")))
                <= .001, "GPU frame time does not match the component timestamps")
    values["opaqueAndMainMs"] = [a + b for a, b in zip(values["character-opaque-depth"], values["character-main"])]
    values["fixedStepMs"] = [0.] + cpu["physicsSamplesMs"]
    for rows in values.values():
        distribution(rows)
    require(all(t > 0 for t in values["frameMs"]), "Missing GPU frame time")
    measured = {key: distribution(rows[discard:]) for key, rows in values.items()}
    return dict(samples=samples, frameCount=count, discard=discard, measured=count-discard,
                gpu=timing["gpu"], resolution=[timing["width"], timing["height"]],
                renderPath=gpu_rows[0]["renderPath"], shadow=runtime["mainLightShadow"],
                singlePassOpaque=timing["singlePassOpaqueActive"], multisampleBytes=sum(sizes),
                gpuOverBudget60Hz=sum(ms > 1000 / 60 for ms in values["frameMs"][discard:]),
                overBudget60Hz=sum(ms > 1000 / 60 for ms in values["totalSamplesMs"][discard:]),
                milliseconds=measured)


def read_trial(folder, discard=90):
    """Read immutable evidence. Accept uncapped, non-capture runs only."""
    folder = Path(folder)
    summary = strict_json((folder / "summary.json").read_bytes())
    for name, filename in (("launch", "launch.json"), ("runtime", "runtime.json"), ("timing", "timing.json"),
                           ("timestamps", "timing.passes.jsonl"), ("csv", "timing.csv")):
        checked(folder / filename, summary[name])
    launch = strict_json((folder / "launch.json").read_bytes())
    for name, filename in (("command", "command.json"), ("actions", "actions.json"), ("log", "player.log")):
        checked(folder / filename, launch[name])
    cmd = strict_json((folder / "command.json").read_bytes())
    require(type(cmd) is list and all(type(arg) is str for arg in cmd), "Expected raw command arguments")
    require(launch["mode"] == "timing" and launch["sync"] is False and launch["code"] == 0
            and not summary["images"] and launch["cacheBefore"] and launch["cacheAfter"]
            and launch["sharedCacheUnchanged"] is True and "--capture-dir" not in cmd and "--capture-frames" not in cmd
            and all(arg in cmd for arg in ("--fixed-frame-step", "--headless", "--smoke-frames", "--gpu-pass-timing"))
            and not launch["env"].get("VK_INSTANCE_LAYERS"), "Not a warm performance trial")
    slot_paths = list((folder / "save").glob("project-*/save-room-graphics-options.json"))
    require(len(slot_paths) == 1, "Expected one project graphics profile")
    slot = slot_paths[0]
    checked(slot, summary["slot"])
    require(strict_json(slot.read_bytes()) == dict(schemaVersion=1, payload=[1, 2, 100]), "Unexpected graphics slot")
    raw = (folder / "player.log").read_bytes()
    require(b"Allocator after unload: buffers=0 images=0" in raw and not any(
        x in raw for x in (b"VUID-", b"[error]", b"SYNC-HAZARD", b"[warning][game-ui]")), "Player diagnostics")
    runtime = strict_json((folder / "runtime.json").read_bytes())
    timing = strict_json((folder / "timing.json").read_bytes())
    require(int(cmd[cmd.index("--smoke-frames") + 1]) == timing["samples"] == launch["frames"],
            "Requested and recorded frame counts differ")
    passes = [strict_json(line) for line in (folder / "timing.passes.jsonl").read_bytes().splitlines()]
    with (folder / "timing.csv").open(encoding="utf8", newline="") as stream:
        trial = measure(timing, runtime, list(csv.DictReader(stream)), passes, discard)
    verify_profile(trial, cmd, launch, strict_json((folder / "engine-settings.json").read_bytes()))
    markers = re.findall(rb"Pipeline cache saved: [^\r\n]*?requests=(\d+), hits=(\d+), feedback=(\d+)", raw)
    require(b"Pipeline cache loaded:" in raw and len(markers) == 1, "Missing pipeline cache telemetry")
    requested, hit, feedback = map(int, markers[0])
    require(requested > 0 and 0 <= hit <= requested == feedback, "Invalid cache telemetry")
    trial["cache"] = dict(requested=requested, hit=hit, feedback=feedback)
    devices = [line.split(",")[:2] for line in (launch["pre"], launch["post"])]
    require(devices[0] == devices[1] and len(devices[0]) == 2 and devices[0][0] == timing["gpu"],
            "GPU or driver identity mismatch")
    trial["driver"] = devices[0][1].strip()
    trial.update(identities={k: launch[k] for k in ("player", "installed", "inputs", "actions", "env")},
                 label=folder.name, slot=summary["slot"], timingHash=summary["timing"])
    return trial


def verify_profile(trial, cmd, launch, settings):
    expected = {1: ["render.antiAliasing=0"], 2: ["render.msaaSamples=2"], 4: []}[trial["samples"]]
    require(launch["profile"] == "2-100" and launch["overrides"] == expected
            and settings == {"schemaVersion": 1, "values": {"render.qualityTier": 2}}
            and trial["shadow"] == dict(activeCascades=4, atlasSize=4096, configuredCascades=4, enabled=True,
                                         quality=2, storageSize=4096, tileSize=2048), "Unexpected quality profile")
    require([arg for prev, arg in zip(cmd, cmd[1:]) if prev == "--set"] == ["runtime.maxFrameRate=0", *expected]
            and cmd.count("--set") == 1 + len(expected)
            and cmd.count("--capture-fps") == 1 and any(a == "--capture-fps" and b == "60" for a, b in zip(cmd, cmd[1:]))
            and not any(x in cmd for x in ("--capture-dir", "--capture-frames", "--screenshot")),
            "Unexpected command overrides, time step or readback")


def compare(trials):
    """Compare equally represented, identity-matched 1x, 2x, 4x groups."""
    require(len(trials) >= 3 and len({trial["timingHash"] for trial in trials}) == len(trials),
            "Missing or repeated trials")
    for key in ("frameCount", "discard", "gpu", "driver", "resolution", "shadow", "renderPath", "identities", "slot"):
        require(all(t[key] == trials[0][key] for t in trials), "Unequal trial field: " + key)
    groups = {samples: [t for t in trials if t["samples"] == samples] for samples in (1, 2, 4)}
    require(all(len(group) * 3 == len(trials) for group in groups.values()), "Unbalanced comparison")
    aggregate = {}
    for samples, group in groups.items():
        require(len({t["multisampleBytes"] for t in group}) == 1, "Allocation drift")
        aggregate[str(samples)] = dict(
            trials=len(group), measured=sum(t["measured"] for t in group),
            gpuOverBudget60Hz=sum(t["gpuOverBudget60Hz"] for t in group),
            overBudget60Hz=sum(t["overBudget60Hz"] for t in group),
            multisampleBytes=group[0]["multisampleBytes"],
            medianAcrossTrials={key: {stat: median(t["milliseconds"][key][stat] for t in group)
                                      for stat in ("median", "p95")} for key in group[0]["milliseconds"]})
    return dict(trials=trials, samples=aggregate)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--discard", type=int, default=90)
    parser.add_argument("trials", type=Path, nargs="+")
    options = parser.parse_args()
    print(json.dumps(compare([read_trial(p, options.discard) for p in options.trials]), indent=2, allow_nan=False))
