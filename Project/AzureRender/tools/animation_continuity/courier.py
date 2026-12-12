"""Replay the CC0 Courier graph with typed movement inputs and private event markers."""
import argparse
import hashlib
import json
import math
from pathlib import Path

from audit import compare, frame_at, run_native, velocity
from source_rotation import confirm_peak


PROJECT = Path(__file__).resolve().parents[2] / "projects" / "Core3CShowcase"


def inputs(case):
    manifest = json.loads((PROJECT / "ASSET-SOURCES.json").read_bytes())
    model = PROJECT / "assets" / "courier.glb"
    rig = PROJECT / "rig.json"
    graph_file = PROJECT / "assets" / "locomotion.json"
    for path in (model, rig, graph_file):
        if hashlib.sha256(path.read_bytes()).hexdigest() != manifest["sha256"][path.name]:
            raise ValueError(f"Asset fingerprint mismatch: {path.name}")
    graph = json.loads(graph_file.read_bytes())
    clips = {state["name"]: state["clip"] for state in graph["states"]}
    for state, marks in case["markers"].items():
        events = [dict(seconds=t, sourceSeconds=t, ordinal=i, name=name, source=state,
                       intParameter=i, floatParameter=0., data=name,
                       objectReferenceParameter={}, messageOptions=0)
                  for i, (t, name) in enumerate(marks)]
        graph.setdefault("eventTracks", []).append(dict(clip=clips[state],
                                                     duration=case["durations"][state], events=events))
    return dict(model=str(model), joints=json.loads(rig.read_bytes())["bones"], rootJoint="hips",
                graph=graph, triggers={})


def movement(case, fps):
    # A patch takes effect at the start of a tick. Frame zero is the bind-time observation.
    result = {frame_at(t, fps) + 1: values for t, values in case["patches"]}
    ramp = case["ramp"]
    first, last = frame_at(ramp["from"], fps), frame_at(ramp["to"], fps)
    for frame in range(first, last + 1):
        fraction = (frame - first) / (last - first)
        result.setdefault(frame + 1, {})[ramp["parameter"]] = ramp["start"] + fraction * (ramp["end"] - ramp["start"])
    return result


def check_sequence(case, fps, rows):
    patches = {t for t, _ in case["patches"]}
    expected = [(frame_at(t, fps) + 1 if t in patches else math.ceil(t * fps - 1e-8), name)
                for t, name in case["states"]]
    entries, events = [], []
    for frame, row in enumerate(rows):
        if row["frame"] != frame:
            raise ValueError(f"Frame discontinuity at {frame}")
        if not entries or entries[-1][1] != row["state"]:
            entries.append((frame, row["state"]))
        for event in row["events"]:
            name, source, ordinal, seconds = event[:4]
            # Script payload includes the publishing state, track time and clip index.
            if (source != event[10] or case["markers"][source][ordinal] != [seconds, name]
                    or event[6] != name or event[11] != seconds or event[12] != seconds):
                raise ValueError(f"Unexpected event payload at {frame}: {event}")
            begin = case["states"][len(entries) - 1][0]
            if source != row["state"] or not -1e-7 <= frame / fps - begin - seconds <= 1/fps + 1e-7:
                raise ValueError(f"Event emitted outside its tick: {frame}, {name}")
            events.append(dict(frame=frame, name=name, state=source, clip=event[13]))
    if entries != expected:
        raise ValueError(f"Unexpected state timing: {entries}, expected {expected}")
    if [e["name"] for e in events] != case["expected"]:
        raise ValueError(f"Unexpected animation event order: {events}")
    return entries, events


def measure_route(case, fps, rows, names):
    if len(rows) != frame_at(case["seconds"], fps) + 1:
        raise ValueError("Incomplete Courier replay")
    entries, events = check_sequence(case, fps, rows)
    # Compare fixed wall-time windows across rates, including stride acceleration
    # and full-speed running, where the active graph state does not change.
    boundaries = sorted([(t, state) for t, state in case["states"]] +
                        [(case["ramp"]["from"], "accelerate"), (case["ramp"]["to"], "run")])
    windows = []
    for index, row in enumerate(rows):
        if set(row["local"]) != names:
            raise ValueError("Incomplete joint coverage")
        if not index:
            continue
        if len(windows) < len(boundaries) and (index - 1) / fps + 1e-8 >= boundaries[len(windows)][0]:
            windows.append(dict(trigger=boundaries[len(windows)][1], frame=index, peak=0.))
        current = windows[-1]
        for name, q in row["local"].items():
            speed = math.hypot(*velocity(rows[index - 1]["local"][name], q, 1/fps))
            if speed > current["peak"]:
                current.update(peak=speed, joint=name, peakFrame=index)
    return dict(fps=fps, frames=len(rows), entries=entries, events=events, windows=windows)


def audit(exe, case):
    document = inputs(case)
    results, failures, confirmed = [], [], []
    for fps in (30, 60, 120):
        rows = run_native(exe, dict(document, fps=fps, frames=frame_at(case["seconds"], fps) + 1,
                                    patches=movement(case, fps)))
        results.append(measure_route(case, fps, rows, set(document["joints"])))
        for flag in compare([], results[-2:]):
            window = next(w for w in results[-1]["windows"] if w["frame"] == flag["frame"])
            proof = confirm_peak(document, rows, fps, window)
            if proof:
                confirmed.append(dict(flag, source=proof))
            else:
                failures.append(flag)
    return dict(joints=len(document["joints"]), runs=results, failures=failures, sourceConfirmed=confirmed)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replay", required=True, type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    case = json.loads(Path(__file__).with_suffix(".json").read_bytes())
    result = audit(args.replay.resolve(), case)
    if args.output:
        with args.output.open("x", encoding="utf8") as file:
            json.dump(result, file, indent=2, allow_nan=False)
    for run in result["runs"]:
        print(run["fps"], "Hz", run["frames"], "frames", len(run["events"]), "events",
              "peak deg/s", round(max(w["peak"] for w in run["windows"]), 3))
    if result["failures"]:
        raise SystemExit(str(result["failures"]))


if __name__ == "__main__":
    main()
