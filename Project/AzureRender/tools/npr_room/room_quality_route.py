"""Recheck paired graphics changes using recorded Room routes without opening a project or save directory."""

import argparse
import json
from itertools import groupby
from pathlib import Path, PureWindowsPath

from .room_graphics_live import check_sync_log, sha
from .room_graphics_restart import matrix_case, strict_json, validate_upscaling
from .room_parity_audit import checked, require


LEVELS = [f"assets:/{name}.azurelevel" for name in ("boot", "asset-load", "entry", "transition", "room")]
EVIDENCE = ("validation.json", "player.log", "runtime.json", "command.json", "actions.json", "steps.json",
            "timing.passes.jsonl", "frames/capture_manifest.json")
RESOLVES = {"character-opaque-resolve", "main-multisample-resolve", "character-outline-mask"}


def allocations(tier, quality, capture, timing):
    require(type(tier) is int and 0 <= tier <= 2, "Invalid quality tier")
    samples = 1 << tier
    modes = (1, 4, 4)
    counts = [quality["requestedSamples"], quality["actualSamples"], capture["rasterizationSamples"],
              capture["requestedRasterizationSamples"], capture["snapshotRasterizationSamples"],
              capture["outlineMaskSamples"], timing["snapshotRasterizationSamples"]]
    require(all(type(x) is int and x == samples for x in counts), "Source or resolve sample mismatch")
    require(type(quality["tier"]) is int and quality["tier"] == tier and quality["source"] == "project"
            and quality["antiAliasing"] == capture["antiAliasing"] == modes[tier]
            and capture["multisampleRequested"] is (tier > 0)
            and not quality["fallback"] and not capture["multisampleFallback"], "Unexpected sampling policy")
    main = quality["mainMultisampleAllocatedBytes"]
    snapshot = timing["snapshotMultisampleAllocatedBytes"]
    require(all(type(b) is int and b >= 0 and bool(b) == (tier > 0)
                for b in (main, snapshot, capture["multisampleBytes"])), "Attachment allocation mismatch")
    return dict(samples=samples, mainBytes=main, snapshotBytes=snapshot)


def route_passes(route, timing, first, tier):
    visits = [[key, len(list(rows))] for key, rows in groupby(route, lambda row: row["levelReference"])]
    require([key for key, _ in visits] == LEVELS and visits[-1][1] == (33 if first else 21),
            "Expected the five-level entry route and the complete interaction sequence")
    require(len(timing) == len(route), "Truncated pass records")
    scaled = 0
    for i, (row, frame) in enumerate(zip(route, timing, strict=True), 1):
        require(row["frame"] == frame["frame"] == i and not any(row[k] for k in
                ("scriptErrors", "presentationErrors", "loadError")), "Invalid route or diagnostics")
        names = [p["name"] for p in frame["passes"] if p["available"] is True]
        require(len(names) == len(set(names)), "Repeated GPU marker")
        if row["levelReference"] != LEVELS[-1]:
            continue
        require({"character-main", "character-opaque-depth", "post-process-hud", "capture"} <= set(names),
                "Missing room pass")
        require(RESOLVES.intersection(names) == (RESOLVES if tier else set()), "Unexpected resolve or mask")
        require(("fsr1-easu" in names) == (not first or i > len(route) - 7), "Scale applied on the wrong room frame")
        scaled += int("fsr1-easu" in names)
    return visits, scaled


def graphics_slot(report, proof):
    require(report["exitCode"] == 0 and report["after"] == proof["after"] and report["cacheAfter"],
            "Missing exit, cache or save evidence")
    records = [(k, v) for k, v in report["after"].items() if PureWindowsPath(k).name == "save-room-graphics-options.json"]
    require(len(records) == 1, "Expected one graphics slot")
    key, state = records[0]
    observed = report["observed"]
    require(observed and observed[-1]["record"] == [state[0], state[2], {"schemaVersion": 1, "payload": proof["payload"]}],
            "Save observation differs from final slot")
    if proof["first"]:
        require(key not in proof["before"], "Initial run had an existing graphics slot")
    else:
        require(len(observed) == 1 and proof["before"].get(key) == state, "Restart rewrote the graphics slot")
    return key, state


def inspect(folder, first, target):
    def read(file):
        return strict_json((folder / file).read_bytes())

    proof = read("proof.json")
    require(type(proof["sync"]) is bool and proof["first"] is first and proof["profile"] == "isolated QA" and proof["unload"] is True
            and proof["payload"] == [1, target, 69] and all(type(i) is int for i in proof["payload"]), "Unexpected route, payload or profile")
    for name in EVIDENCE:
        checked(folder / name, proof["hashes"][name])
    log = (folder / "player.log").read_bytes()
    if proof["sync"]:
        check_sync_log(log)
    require(b"Allocator after unload: buffers=0 images=0" in log and not any(
        flag in log for flag in (b"[error]", b"[warning][game-ui]", b"VUID-", b"SYNC-HAZARD")), "Player diagnostics")
    verification = read("validation.json")
    steps = read("steps.json")["steps"]
    require(verification["passed"] and all(q["passed"] for q in verification["steps"]), "Input replay failed")
    clicks = [out["value"]["clicked"] for step, out in zip(steps, verification["steps"], strict=True)
              if step["op"] == "input"]
    choice = "settings-quality-high" if target == 2 else "settings-quality-low"
    require(clicks == proof["actions"] == ["display-toggle"] + (["settings-scale-percent", choice] if first else []),
            "Unexpected UI action")
    tier = 1 if first else target
    runtime, capture, timing = map(read, ("runtime.json", "frames/capture_manifest.json", "timing.json"))
    require(runtime["activeScripts"] == 8 and not runtime["scriptErrors"] and not runtime["presentationErrors"]
            and runtime["scene"] == "room" and len(runtime["nodes"]) == proof["nodes"], "Wrong room or script errors")
    require(capture["viewFogMatch"] == timing["viewFogMatch"] == "matched"
            and capture["sceneAttachmentFormats"] in ([97, 129, 37], [97, 130, 37]), "Fog or stencil mismatch")
    quality = runtime["renderQuality"]
    case = matrix_case(tier, 50)
    case["name"] = f"q{tier}-s69"
    case["scene"], case["slot"]["payload"][2] = [883, 497], 69
    require([capture["sceneRenderWidth"], capture["sceneRenderHeight"]] == case["scene"]
            and [capture["width"], capture["height"]] == case["output"], "Unexpected raster or display size")
    require(runtime["mainLightShadow"] == proof["shadow"] == case["shadow"]
            and proof["quality"] == quality and proof["upscale"] == runtime["sceneUpscaling"], "Report mismatch")
    route = runtime["routeFrames"]
    require(capture["capturedFrames"] == capture["renderedFrames"] == len(route), "Incomplete capture")
    rows = [strict_json(line) for line in (folder / "timing.passes.jsonl").read_bytes().splitlines()]
    visits, scaled = route_passes(route, rows, first, tier)
    count = validate_upscaling(case, runtime["sceneUpscaling"], len(route))
    observed = sum(p["name"] == "fsr1-easu" and p["available"] for row in rows for p in row["passes"])
    require(visits == proof["visits"] and visits[-1][1] == proof["roomFrames"] and
            scaled == proof["scaledRoomFrames"] and count == observed, "Upscale mismatch")
    return dict(player=proof["player"], preview=proof["preview"], sync=proof["sync"], nodes=proof["nodes"],
                tier=tier, visits=visits, scaledRoomFrames=scaled, shadow=case["shadow"],
                slot=graphics_slot(read("run-report.json"), proof), proof=sha(folder / "proof.json"),
                timing=sha(folder / "timing.json"), **allocations(tier, quality, capture, timing))


def compare(initial, repeat, target):
    require(type(target) is int and target in (0, 2), "Expected a change from balanced to low or high")
    before, after = inspect(initial, True, target), inspect(repeat, False, target)
    require(all(before[k] == after[k] for k in ("player", "preview", "sync", "slot", "nodes")),
            "Different installation, validation mode, project or save across the pair")
    return dict(initial=before, repeat=after)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("initial", type=Path)
    parser.add_argument("repeat", type=Path)
    parser.add_argument("--target", type=int, choices=(0, 2), required=True)
    args = parser.parse_args()
    print(json.dumps(compare(args.initial, args.repeat, args.target), indent=2, allow_nan=False))
