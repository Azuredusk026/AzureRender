"""Replay synthetic trigger input and measure local angular velocities in degrees/s."""
import argparse
import json
import math
import subprocess
from copy import deepcopy
from pathlib import Path


def unit(q):
    if len(q) != 4 or not all(type(x) in (int, float) and math.isfinite(x) for x in q):
        raise ValueError("Expected a finite xyzw quaternion")
    length = math.hypot(*q)
    if not math.isclose(length, 1, abs_tol=1e-5):
        raise ValueError("Expected a unit quaternion")
    return [x / length for x in q]


def velocity(previous, current, dt):
    """Log map of current * inverse(previous), expressed in the parent frame."""
    if not math.isfinite(dt) or dt <= 0:
        raise ValueError("Sample time must increase")
    a, b, c, d = unit(previous)
    x, y, z, w = unit(current)
    scalar = x*a + y*b + z*c + w*d
    axis = (x*d - w*a - y*c + z*b, y*d - w*b - z*a + x*c, z*d - w*c - x*b + y*a)
    length = math.hypot(*axis)
    if not length:
        return (0., 0., 0.)
    scale = 2 * math.degrees(math.atan2(length, abs(scalar))) / (length * dt)
    return tuple(component * (-scale if scalar < 0 else scale) for component in axis)


def frame_at(seconds, fps):
    value = seconds * fps
    if seconds < 0 or not math.isclose(value, round(value), abs_tol=1e-8):
        raise ValueError("Input must align with a frame")
    return round(value)


def schedule(data, fps):
    end = frame_at(data["seconds"], fps)
    events = {}
    last = 0
    for seconds, trigger, target in data["events"]:
        frame = frame_at(seconds, fps)
        if frame < 2 or not last < frame < end:
            raise ValueError("Expected distinct ordered events inside the recording")
        events[frame] = (trigger, target)
        last = frame
    if not events or data["version"] != 1:
        raise ValueError("Expected a version 1 replay with at least one event")
    return end, events


def replay(exe, data, fps, cut):
    end, events = schedule(data, fps)
    document = deepcopy(data)
    if cut:
        for edge in document["graph"]["transitions"]:
            edge["blendSeconds"] = 0
    document.update(fps=fps, frames=end + 1, triggers={k: v[0] for k, v in events.items()})
    return run_native(exe, document)


def run_native(exe, document):
    result = subprocess.run([exe], input=json.dumps(document, allow_nan=False),
                            text=True, stdout=subprocess.PIPE, check=True, timeout=30)
    return [json.loads(line) for line in result.stdout.splitlines()]


def measure(data, fps, rows, trace=None, cut=False):
    end, events = schedule(data, fps)
    if len(rows) != end + 1:
        raise ValueError("Incomplete replay")
    graph = data["graph"]
    state = graph["initial"]
    clips = {s["name"]: s["clip"] for s in graph["states"]}
    bones = {bone["name"] for bone in data["bones"]}
    prior = {}
    previous_end = 0.
    interruptions = 0
    windows = []
    entered = 0
    samples = 0
    for index, row in enumerate(rows):
        if index in events:
            source = state
            trigger, state = events[index]
            interrupted = index - 1 < previous_end - 1e-7
            duration = next(edge["blendSeconds"] for edge in graph["transitions"]
                            if edge["from"] == source and edge["to"] == state)
            previous_end = index - 1 + (0 if cut else duration * fps)
            interruptions += int(interrupted)
            entered = index
            windows.append(dict(frame=index, trigger=trigger, state=state, peak=0.,
                                interruptsFade=interrupted,
                                entryDelta=0., rootSpeed=0.))
        time = (index - entered + int(entered != 0)) / fps
        if row["frame"] != index or row["state"] != state or not math.isclose(row["time"], time, abs_tol=1e-7):
            raise ValueError(f"Unexpected frame, state or clip time at {index}")
        if row["local"].keys() != bones:
            raise ValueError(f"Joint set changed at {index}")
        active = row["samples"]
        samples = max(samples, len(active))
        if (not math.isclose(sum(s["weight"] for s in active), 1, abs_tol=1e-6)
                or any(s["weight"] <= 0 for s in active)
                or not any(s["clip"] == clips[state] and math.isclose(s["seconds"], time, abs_tol=1e-7)
                           for s in active)):
            raise ValueError(f"Missing target or invalid sample weights at {index}")
        if index > previous_end + 1e-7 and len(active) != 1:
            raise ValueError(f"Outgoing samples beyond transition at frame {index}")
        if len(row["root"]) != 3 or not all(math.isfinite(x) for x in row["root"]):
            raise ValueError(f"Invalid root at {index}")
        if not index:
            continue
        last = rows[index - 1]
        current = {name: velocity(last["local"][name], q, 1/fps) for name, q in row["local"].items()}
        if windows:
            event = windows[-1]
            root_speed = math.dist(row["root"], last["root"]) * fps
            event["rootSpeed"] = max(event["rootSpeed"], root_speed)
            for name, vector in current.items():
                speed = math.hypot(*vector)
                if speed > event["peak"]:
                    event.update(peak=speed, joint=name, peakFrame=index)
                if index == entered and prior:
                    delta = math.dist(prior[name], vector)
                    if delta > event["entryDelta"]:
                        event.update(entryDelta=delta, entryJoint=name)
        if trace:
            trace.write(json.dumps(dict(frame=index, state=state, degreesPerSecond=current),
                                   allow_nan=False) + "\n")
        prior = current
    if len(rows[-1]["samples"]) != 1:
        raise ValueError("Outgoing samples still active at end")
    return dict(fps=fps, frames=len(rows), maxActive=samples, interrupted=interruptions, windows=windows)


def check_sources(data, fps, rows):
    """At a trigger, every outgoing clock keeps its phase and relative contribution."""
    _, events = schedule(data, fps)
    source = data["graph"]["initial"]
    for index, (trigger, target) in events.items():
        edge = next(e for e in data["graph"]["transitions"] if e["from"] == source and e["to"] == target)
        source = target
        duration = edge["blendSeconds"]
        previous = rows[index - 1]["samples"]
        for tick in range(index, min(len(rows), index + math.ceil(duration * fps))):
            if tick != index and tick in events:
                break
            elapsed = (tick - index + 1) / fps
            if elapsed >= duration:
                break
            fade = elapsed / duration
            observed = rows[tick]["samples"]
            if len(observed) != len(previous) + 1:
                raise ValueError(f"{trigger} lost a source clock at frame {tick}")
            for before, after in zip(previous, observed[:-1], strict=True):
                if (before["clip"] != after["clip"]
                        or not math.isclose(before["seconds"] + elapsed, after["seconds"], abs_tol=1e-7)
                        or not math.isclose(before["weight"] * (1 - fade), after["weight"], abs_tol=1e-6)):
                    raise ValueError(f"Outgoing sample discontinuity at frame {tick}")
            if not math.isclose(observed[-1]["weight"], fade, abs_tol=1e-6):
                raise ValueError(f"Unexpected target weight at frame {tick}")


def check_pose(ref, row):
    for name, q in ref["local"].items():
        other = row["local"][name]
        if min(math.dist(q, other), math.dist(q, [-x for x in other])) > 1e-5:
            raise ValueError(f"Joint {name} did not settle at frame {row['frame']}")
    if math.dist(ref["root"], row["root"]) > 1e-5:
        raise ValueError(f"Root did not settle at frame {row['frame']}")


def settled(data, fps, reference, actual):
    """Require the same final poses, including the first settled tick after each fade."""
    _, events = schedule(data, fps)
    source = data["graph"]["initial"]
    until = 0.
    for index, (ref, row) in enumerate(zip(reference, actual, strict=True)):
        if index in events:
            _, state = events[index]
            edge = next(e for e in data["graph"]["transitions"] if e["from"] == source and e["to"] == state)
            until = index - 1 + edge["blendSeconds"] * fps
            source = state
        if index >= until - 1e-7:
            check_pose(ref, row)


def compare(cut, mixed):
    """A position step doubles apparent speed at double fps. Smooth motion converges."""
    failures = []
    for reference, trial in ((cut, False), (mixed, True)):
        for lo, hi in zip(reference, reference[1:]):
            if hi["fps"] != 2 * lo["fps"]:
                raise ValueError("Expected successive doublings of frame rate")
            for a, b in zip(lo["windows"], hi["windows"], strict=True):
                # The log slope halfway between constant speed and a one-frame step.
                if a["peak"] <= 0 or b["peak"] <= 0 or (b["peak"] < math.sqrt(2) * a["peak"]) != trial:
                    failures.append(dict(trigger=b["trigger"], frame=b["frame"], fps=hi["fps"],
                                         mode="mixed" if trial else "cut", low=a["peak"], high=b["peak"]))
    return failures


def check_inertia(mixed, inertial):
    """Require less entry impulse at each trigger, and convergence at finer steps."""
    if not mixed or len(mixed) != len(inertial):
        raise ValueError("Missing inertial replay")
    prior = None
    for base, trial in zip(mixed, inertial, strict=True):
        if trial["maxActive"] != 1 or base["fps"] != trial["fps"]:
            raise ValueError("Expected a single live target at the reference rate")
        for ref, entry in zip(base["windows"], trial["windows"], strict=True):
            if ref["frame"] != entry["frame"] or entry["entryDelta"] >= ref["entryDelta"]:
                raise ValueError(f"Entry impulse not reduced at {entry['frame']}")
        worst = max(w["entryDelta"] for w in trial["windows"])
        if prior is not None and worst >= prior:
            raise ValueError("Entry velocity changes do not converge")
        prior = worst


def audit(exe, data, output=None):
    result = {"cut": [], "mixed": [], "inertial": []}
    enabled = deepcopy(data)
    enabled["graph"]["inertialization"] = {"schemaVersion": 1}
    for fps in (30, 60, 120):
        for mode, reports in result.items():
            rows = replay(exe, enabled if mode == "inertial" else data, fps, mode == "cut")
            if output:
                with (output / f"{mode}-{fps}.jsonl").open("x", encoding="utf8") as trace:
                    reports.append(measure(data, fps, rows, trace, cut=mode == "cut"))
            else:
                reports.append(measure(data, fps, rows, cut=mode == "cut"))
            if mode == "cut":
                reference = rows
            else:
                if mode == "mixed":
                    check_sources(data, fps, rows)
                elif not all(rows[i]["inertial"] for i in schedule(data, fps)[1]):
                    raise ValueError("Missing inertial history at an input edge")
                settled(data, fps, reference, rows)
    check_inertia(result["mixed"], result["inertial"])
    result["failures"] = compare(result["cut"], result["mixed"])
    result["failures"].extend(dict(flag, mode="inertial") for flag in compare([], result["inertial"]))
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--replay", type=Path, required=True)
    parser.add_argument("--case", type=Path, default=Path(__file__).with_name("seated.json"))
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    if args.output:
        args.output.mkdir(parents=True)
    result = audit(args.replay.resolve(), json.loads(args.case.read_bytes()), args.output)
    if args.output:
        (args.output / "summary.json").write_text(json.dumps(result, indent=2, allow_nan=False), encoding="utf8")
    for mode in ("cut", "mixed", "inertial"):
        for report in result[mode]:
            events = report["windows"]
            print(mode, report["fps"], "fps", report["frames"], "frames", len(events), "events",
                  "peak deg/s", round(max(x["peak"] for x in events), 3),
                  "entry velocity delta deg/s", round(max(x["entryDelta"] for x in events), 3))
    if result["failures"]:
        raise SystemExit(str(result["failures"]))


if __name__ == "__main__":
    main()
