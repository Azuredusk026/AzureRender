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


HOST_TOOLS = ("ctest.exe", "cl.exe", "link.exe", "ninja.exe", "msbuild.exe", "glslc.exe", "dxc.exe")
HOST_INTERVAL_MS = 100


def monitored_process(executable):
    """Sample editor, player, native test and build processes without collecting other names."""
    name = executable.casefold()
    return name in HOST_TOOLS or (name.startswith("azure") and name.endswith(".exe"))


def host_policy():
    return {"version": 1, "prefix": "azure", "executables": list(HOST_TOOLS), "intervalMs": HOST_INTERVAL_MS}


def verify_host_sampling(processes, elapsed):
    policy = processes.get("policy")
    require(type(policy) is dict and policy == host_policy()
            and type(policy["version"]) is int and type(policy["intervalMs"]) is int,
            "Incomplete host sampling policy")
    rows = processes["watch"]
    # Allow scheduler jitter up to five scheduled polls at either end and between samples.
    limit = 5 * HOST_INTERVAL_MS / 1000
    points = [0., *(stamp for stamp, _ in rows), elapsed]
    longest = max(b - a for a, b in zip(points, points[1:]))
    require(longest <= limit and len(rows) >= 2 and all(ids for _, ids in rows[:-1]),
            "Incomplete host sampling window")
    return {"hostPolicy": policy, "maxGapSeconds": longest}


def distribution(values):
    require(values and all(type(v) in (float, int) and math.isfinite(v) and v >= 0 for v in values),
            "Invalid measurement")
    ordered = sorted(values)
    return dict(median=median(ordered), p95=ordered[math.ceil(len(ordered) * .95) - 1], maximum=ordered[-1])


def require_count(rows, count):
    require(len(rows) == count, "Incomplete frame sequence")
    for expected, row in enumerate(rows, 1):
        require(type(row["frame"]) in (int, str) and str(row["frame"]) == str(expected), "Frame order mismatch")


def measure(timing, runtime, gpu_rows, passes, discard, *, pass_groups=False):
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
    if pass_groups:
        values["resolvePairMs"] = [
            a + b for a, b in zip(values["character-opaque-resolve"], values["main-multisample-resolve"], strict=True)]
        values["opaqueMainAndResolvesMs"] = [
            a + b for a, b in zip(values["opaqueAndMainMs"], values["resolvePairMs"], strict=True)]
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


def read_trial(folder, discard=90, *, lighting=False, strict_host=False, pass_groups=False):
    """Read immutable evidence. Accept uncapped, non-capture runs only."""
    require(not strict_host or lighting, "Strict host sampling requires a shared-lighting trial")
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
        trial = measure(timing, runtime, list(csv.DictReader(stream)), passes, discard, pass_groups=pass_groups)
    if lighting:
        trial.update(lighting_record(runtime["renderQuality"], raw, trial["samples"]))
        require(launch.get("policy") == ("pixel" if trial["shared"] else "baseline")
                and launch.get("label") == folder.name and summary.get("render") == runtime["renderQuality"]
                and summary.get("shadow") == runtime["mainLightShadow"] and summary.get("upscale") == runtime["sceneUpscaling"]
                and summary.get("snapshotBytes") == timing["snapshotMultisampleAllocatedBytes"],
                "Conflicting lighting evidence")
        trial["processSampling"] = lighting_isolation(
            trial, launch, strict_json((folder / "processes.json").read_bytes()),
            strict_json((folder / "cache-check.json").read_bytes()), strict_host=strict_host)
    verify_profile(trial, cmd, launch, strict_json((folder / "engine-settings.json").read_bytes()),
                   shared=trial.get("shared", False))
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


def verify_profile(trial, cmd, launch, settings, *, shared=False):
    expected = {1: ["render.antiAliasing=0"], 2: ["render.msaaSamples=2"], 4: []}[trial["samples"]]
    require(launch["profile"] == "2-100" and launch["overrides"] == expected
            and settings == {"schemaVersion": 1, "values": {"render.qualityTier": 2}}
            and trial["shadow"] == dict(activeCascades=4, atlasSize=4096, configuredCascades=4, enabled=True,
                                         quality=2, storageSize=4096, tileSize=2048), "Unexpected quality profile")
    if shared:
        require(trial["samples"] in (2, 4), "Shared lighting requires MSAA")
        expected = ["render.msaaSharedLighting=true", *expected]
    require([arg for prev, arg in zip(cmd, cmd[1:]) if prev == "--set"] == ["runtime.maxFrameRate=0", *expected]
            and cmd.count("--set") == 1 + len(expected)
            and cmd.count("--capture-fps") == 1 and any(a == "--capture-fps" and b == "60" for a, b in zip(cmd, cmd[1:]))
            and not any(x in cmd for x in ("--capture-dir", "--capture-frames", "--screenshot")),
            "Unexpected command overrides, time step or readback")


def lighting_record(quality, log, samples):
    """Match the requested mode to the report, cache group and actual pipeline creation."""
    flags = quality.get("sharedLighting")
    require(type(flags) is dict and type(flags.get("requested")) is bool and samples in (2, 4),
            "Expected an explicit MSAA lighting report")
    enabled = flags["requested"]
    require(flags.get("available") is True and flags.get("eligible") is enabled
            and flags.get("reason") == ("" if enabled else "disabled")
            and quality.get("settings", {}).get("render.msaaSharedLighting", {}).get("value") is enabled,
            "Lighting setting or eligibility mismatch")
    ready = re.findall(rb"MSAA shared lighting pipelines ready: samples=(\d+)", log)
    require({int(v) for v in ready} == ({samples} if enabled else set()), "Lighting pipeline mismatch")
    cache = re.findall(rb"Pipeline cache loaded: bytes=(\d+), state=loaded, profile=(\d+), indexed=([01]), "
                       rb"multisampled=1, sharedLighting=([01])", log)
    require(len(cache) == 1, "Missing or ambiguous lighting cache profile")
    size, profile, indexed, shared = map(int, cache[0])
    require(size > 0 and profile > 0 and bool(shared) is enabled, "Unexpected cold or mixed cache")
    return dict(shared=enabled, cacheProfile=profile, indexed=bool(indexed))


def lighting_isolation(trial, launch, processes, snapshots, *, strict_host=False):
    """Check telemetry from the trial, including the exact device cache used for lighting."""
    pid, rows = processes.get("pid"), processes.get("watch")
    elapsed = launch.get("elapsed")
    require(type(pid) is int and pid > 0 and type(rows) is list and rows
            and type(elapsed) in (int, float) and math.isfinite(elapsed) and elapsed > 0,
            "Missing process sampling")
    last, observed = -1., 0
    for row in rows:
        require(type(row) is list and len(row) == 2, "Incorrect process sample")
        stamp, ids = row
        require(type(stamp) in (int, float) and math.isfinite(stamp) and 0 <= stamp <= elapsed + .001
                and stamp > last and type(ids) is list and len(ids) <= 1
                and all(type(value) is int and value == pid for value in ids), "Overlapping or invalid process sample")
        last, observed = stamp, observed + len(ids)
    require(observed > 0, "No player observed")
    require(type(snapshots.get("before")) is dict and snapshots["before"] == snapshots.get("after")
            and launch.get("sharedCacheUnchanged") is True, "Development cache changed")
    suffix = f'-{trial["cacheProfile"]:016x}.azpc'
    for field in ("cacheBefore", "cacheAfter"):
        items = launch.get(field)
        require(type(items) is dict, "Missing local cache inventory")
        matches = [v for k, v in items.items() if k.endswith(suffix)]
        require(len(matches) == 1 and type(matches[0]) is list and len(matches[0]) == 3
                and type(matches[0][0]) is str and re.fullmatch(r"[0-9a-f]{64}", matches[0][0])
                and all(type(v) is int and v > 0 for v in matches[0][1:]), "Invalid or ambiguous local cache")
    result = dict(samples=len(rows), observed=observed)
    if strict_host or "policy" in processes:
        result.update(verify_host_sampling(processes, elapsed))
    return result


def compare_lighting(trials):
    """Pair default and shared lighting at each fixed sample count, preserving individual timings."""
    require(len(trials) >= 2 and len({t["timingHash"] for t in trials}) == len(trials),
            "Missing or repeated lighting trials")
    require(all(t["milliseconds"].keys() == trials[0]["milliseconds"].keys() for t in trials),
            "Inconsistent timing groups")
    policies = [t.get("processSampling", {}).get("hostPolicy") for t in trials]
    require(all(item == policies[0] for item in policies), "Cannot mix host sampling policies")
    for key in ("frameCount", "discard", "gpu", "driver", "resolution", "shadow", "renderPath", "identities",
                "slot", "indexed", "singlePassOpaque"):
        require(all(t[key] == trials[0][key] for t in trials), "Unequal lighting trial field: " + key)
    require(all(type(t["shared"]) is bool and t["samples"] in (2, 4) for t in trials), "Unexpected lighting trial")
    summaries = {}
    profiles = {}
    for sample in sorted({t["samples"] for t in trials}):
        paired = [t for t in trials if t["samples"] == sample]
        require(len({t["multisampleBytes"] for t in paired}) == 1, "MSAA attachment size drift")
        by_policy = {}
        for shared, name in ((False, "sample"), (True, "shared")):
            group = [t for t in paired if t["shared"] is shared]
            require(2 * len(group) == len(paired), "Unbalanced lighting comparison")
            profiles.setdefault(name, group[0]["cacheProfile"])
            require(all(item["cacheProfile"] == profiles[name] for item in group), "Cache profile drift")
            by_policy[name] = dict(
                trials=len(group), measured=sum(item["measured"] for item in group),
                gpuOverBudget60Hz=sum(item["gpuOverBudget60Hz"] for item in group),
                overBudget60Hz=sum(item["overBudget60Hz"] for item in group),
                medianAcrossTrials={key: {stat: median(t["milliseconds"][key][stat] for t in group)
                                          for stat in ("median", "p95")} for key in group[0]["milliseconds"]})
        base = by_policy["sample"]["medianAcrossTrials"]["frameMs"]["median"]
        candidate = by_policy["shared"]["medianAcrossTrials"]["frameMs"]["median"]
        summaries[str(sample)] = dict(policies=by_policy, multisampleBytes=paired[0]["multisampleBytes"],
                                      relativeGpuReduction=1 - candidate / base)
    require(profiles["sample"] != profiles["shared"], "Lighting cache collision")
    return dict(trials=trials, samples=summaries, cacheProfiles=profiles)


def compare(trials):
    """Compare equally represented, identity-matched 1x, 2x, 4x groups."""
    require(len(trials) >= 3 and len({trial["timingHash"] for trial in trials}) == len(trials),
            "Missing or repeated trials")
    require(all(t["milliseconds"].keys() == trials[0]["milliseconds"].keys() for t in trials),
            "Inconsistent timing groups")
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
    parser.add_argument("--lighting", action="store_true", help="Pair MSAA lighting policies at 2x or 4x")
    parser.add_argument("--strict-host", action="store_true", help="Require native GPU test, CTest and build monitoring with --lighting")
    parser.add_argument("--pass-groups", action="store_true",
                        help="Sum paired resolve and scene pass durations within each frame before computing quantiles")
    parser.add_argument("trials", type=Path, nargs="+")
    options = parser.parse_args()
    run = compare_lighting if options.lighting else compare
    trials = [read_trial(p, options.discard, lighting=options.lighting, strict_host=options.strict_host,
                         pass_groups=options.pass_groups) for p in options.trials]
    print(json.dumps(run(trials), indent=2, allow_nan=False))
