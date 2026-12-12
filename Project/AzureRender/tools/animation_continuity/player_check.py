"""Compare paired AzurePlayer raster traces, gameplay clocks, Lua event saves and soles."""
import argparse
import hashlib
import json
import math
from pathlib import Path

from audit import velocity


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def contact_metrics(samples, takeoff, contact):
    during = [min(pair) for pair in samples[contact:]]
    breaches = [[i+1, min(pair)*1000] for i, pair in enumerate(samples) if min(pair) < 0]
    return dict(preContactMm=min(samples[contact-1])*1000, belowPlaneMm=breaches,
                landingRangeMm=[min(during)*1000, max(during)*1000],
                bothFeetMaxMm=max(max(pair) for pair in samples[contact+1:])*1000,
                jumpMinMm=min(min(pair) for pair in samples[takeoff:])*1000)


def trace(folder):
    report = read(folder / "runtime.json")
    route = report["routeFrames"]
    poses = [json.loads(line) for line in (folder / "pose-frames.jsonl").read_bytes().splitlines()]
    selection = read(folder / "selection.json")
    save, = (folder / "profile").rglob("save-motion-events.json")
    events = read(save)["payload"]
    if not all(pose.get("nodes", {}).get("worker") for pose in poses):
        raise ValueError("Missing player node")
    if report["scriptErrors"] or report["presentationErrors"] or len(poses) != 116 or len(route) != len(poses):
        raise ValueError("Incomplete player run")
    if "Allocator after unload: buffers=0 images=0" not in (folder / "player.log").read_text(errors="replace"):
        raise ValueError("Player did not complete shutdown")
    marker_set = read(Path(__file__).with_name("courier.json"))["markers"]
    expected = ["push", "lift", "float", "apex", "contact", "dust", "settle", "recover"]
    if [event[1] for event in events] != expected:
        raise ValueError(f"Unexpected dispatch order in {save}")
    clocks = []
    for elapsed, name, source, ordinal, state, seconds, clip in events:
        tick = math.ceil(elapsed * 30 - 1e-7)
        anim = route[tick-1]["animations"][0]
        if (marker_set[source][ordinal] != [seconds, name] or state != source or anim["clip"] != clip
                or not -1e-7 <= anim["time"] - seconds <= 1/30 + 1e-7):
            raise ValueError(f"Lua event {name} does not match playback at {tick}")
        clocks.append(tick)
    if clocks[4] != clocks[5]:
        raise ValueError("Simultaneous contact and dust cues separated")
    samples, arms = [], {}
    for i, (pose, frame) in enumerate(zip(poses, route, strict=True)):
        row = pose["nodes"]["worker"]
        animation = frame["animations"][0]
        if (frame["frame"] != i+1 or pose["frame"] != i
                or animation["clip"] != row["animation"]["clip"]
                or animation["time"] != row["animation"]["seconds"]):
            raise ValueError(f"Raster clock mismatch at {i+1}")
        v = {point["index"]: point["world"][1] for point in row["vertices"]}
        if not all(map(math.isfinite, v.values())):
            raise ValueError(f"Nonfinite sole at {i+1}")
        heights = [min(v[x] for x in selection["soles"][side]) for side in ("left", "right")]
        samples.append(heights)
        joints = {item["index"]: item["localRotation"] for item in row["joints"]}
        for label, index in selection["joints"].items():
            if label.endswith(("Arm", "Hand", "Shoulder")):
                arms.setdefault(label, []).append(joints[index])
    takeoff, contact = clocks[0] - 1, clocks[4] - 1
    if (route[takeoff]["characters"][0]["grounded"] or not route[contact]["characters"][0]["grounded"]
            or not all(f["characters"][0]["grounded"] for f in route[contact:])):
        raise ValueError("Physical support does not match jump and landing events")
    arcs = {name: sum(math.hypot(*velocity(a, b, 1)) for a, b in zip(series[takeoff-1:], series[takeoff:]))
            for name, series in arms.items()}
    if len(arcs) != 8 or not all(x > 0 for x in arcs.values()):
        raise ValueError("Expected animated arms")
    return dict(selection=selection, events=events, characters=[r["characters"] for r in route], arms=arms,
                metrics=dict(player=read(folder/"player.json")["sha256"], cues=dict(zip(expected, clocks)),
                             graph=digest(folder/"assets/worker.json"), armArcDegrees=arcs,
                             **contact_metrics(samples, takeoff, contact)))


def evaluate(candidate, control=None):
    after = trace(candidate)
    model = after["selection"]["model"]
    b = after["metrics"]
    source = after["selection"]["sha256"]
    fitted = candidate / "fit.json"
    target = read(fitted)["output"] if fitted.is_file() else source
    if digest(candidate / "assets" / (model+".glb")) != target:
        raise ValueError("Mesh fingerprint mismatch")
    ok = b["jumpMinMm"] >= 0 and b["landingRangeMm"][1] <= 1 and b["bothFeetMaxMm"] <= 1
    result = dict(model=model, source=source, target=target, candidate=b, jumpContactPassed=ok,
                  allFramesAbovePlane=not b["belowPlaneMm"])
    if control is None:
        return result
    before = trace(control)
    if not fitted.is_file() or digest(control / "assets" / (model+".glb")) != source:
        raise ValueError("Paired checks require the original input and its fitted output")
    for field in ("selection", "events", "characters", "arms"):
        if before[field] != after[field]:
            raise ValueError(f"Unexpected change in {field}")
    a = before["metrics"]
    for field in ("graph", "player"):
        if a[field] != b[field]:
            raise ValueError(f"Mismatched {field} fingerprints")
    result["control"] = a
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--control", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    result = evaluate(args.candidate, args.control)
    with args.output.open("x", encoding="utf8") as stream:
        json.dump(result, stream, indent=2, allow_nan=False)
    print(result["candidate"])
    if not result["jumpContactPassed"]:
        raise SystemExit("Landing contact failed")
    if not result["allFramesAbovePlane"]:
        raise SystemExit("Independent below-plane samples found outside jump")
