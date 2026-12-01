"""Validate separate JSON evidence for state order, controller weights and audio timing.

Input schemas are exercised in test_animation_replay_checks.py. Omitted evidence
is reported as unavailable. The CLI writes all three results before failing.
"""
import argparse
import json
import math
from pathlib import Path


def status(passed):
    return "passed" if passed else "failed"


def number(value):
    if type(value) not in (float, int) or not math.isfinite(value):
        raise ValueError("Expected a finite number")
    return value


def nonnegative(value):
    value = number(value)
    if value < 0:
        raise ValueError("Expected a nonnegative number")
    return value


def frame_number(value):
    if type(value) is not int or value < 0:
        raise ValueError("Expected a nonnegative frame index")
    return value


def label(value):
    if not isinstance(value, str) or not value.strip():
        raise ValueError("Expected a named state, channel or cue")
    return value


def check_sequence(data):
    expected = []
    for row in data["expected"]:
        lo, hi = map(nonnegative, row["entryWindowSeconds"])
        if hi < lo:
            raise ValueError("An entry window ends before it begins")
        expected.append((label(row["state"]), lo, hi))
    entries = []
    previous_frame, previous_time = -1, -1
    for row in data["observed"]:
        state, frame, time = label(row["state"]), frame_number(row["frame"]), nonnegative(row["seconds"])
        if frame <= previous_frame or time < previous_time:
            raise ValueError("State observations must be ordered by frame and time")
        if not entries or state != entries[-1]["state"]:
            entries.append(dict(state=state, frame=frame, seconds=time))
        previous_frame, previous_time = frame, time
    states = [entry["state"] for entry in entries]
    wanted = [state for state, _, _ in expected]
    if not wanted:
        raise ValueError("At least one expected state is required")
    timing = []
    if states == wanted:
        for entry, (_, lo, hi) in zip(entries, expected, strict=True):
            if not lo <= entry["seconds"] <= hi:
                timing.append({**entry, "entryWindowSeconds": [lo, hi]})
    return dict(status=status(states == wanted and not timing), expectedStates=wanted,
                observedStates=states, entries=entries, timingFailures=timing)


def weight_samples(rows):
    samples = {}
    for row in rows:
        frame = frame_number(row["frame"])
        if frame in samples or not isinstance(row["weights"], dict) or not row["weights"]:
            raise ValueError("Expected unique weight frames with named channels")
        samples[frame] = {label(channel): number(value) for channel, value in row["weights"].items()}
    if not samples:
        raise ValueError("At least one weight frame is required")
    return samples


def check_weights(data):
    tolerance = nonnegative(data["tolerance"])
    reference, observed = (weight_samples(data[key]) for key in ("reference", "observed"))
    compared = 0
    worst = None
    channels = []
    for frame in sorted(reference.keys() & observed.keys()):
        expected, actual = reference[frame], observed[frame]
        if expected.keys() != actual.keys():
            channels.append(dict(frame=frame, missing=sorted(expected.keys() - actual.keys()),
                                 extra=sorted(actual.keys() - expected.keys())))
        for channel in sorted(expected.keys() & actual.keys()):
            difference = number(abs(actual[channel] - expected[channel]))
            compared += 1
            if worst is None or difference > worst["error"]:
                worst = dict(frame=frame, channel=channel, expected=expected[channel],
                             observed=actual[channel], error=difference)
    missing, extra = sorted(reference.keys() - observed.keys()), sorted(observed.keys() - reference.keys())
    matched = not missing and not extra and not channels
    return dict(status=status(matched and worst is not None and worst["error"] < tolerance),
                tolerance=tolerance, comparedWeights=compared, worst=worst,
                missingFrames=missing, extraFrames=extra, channelMismatches=channels)


def check_audio(data):
    if data["clock"] != "ordinary":
        return dict(status="unavailable", reason="Ordinary-clock audio evidence is required")
    tolerance = nonnegative(data["toleranceSeconds"])
    expected, observed = ([(label(row["cue"]), nonnegative(row["seconds"])) for row in data[key]]
                          for key in ("expected", "observed"))
    if not expected:
        raise ValueError("At least one expected audio cue is required")
    wanted, played = ([cue for cue, _ in rows] for rows in (expected, observed))
    durations = []
    if played == wanted:
        for (cue, source), (_, runtime) in zip(expected, observed, strict=True):
            difference = abs(runtime - source)
            durations.append(dict(cue=cue, expectedSeconds=source, observedSeconds=runtime,
                                  errorSeconds=difference, withinTolerance=difference < tolerance))
    return dict(status=status(played == wanted and all(row["withinTolerance"] for row in durations)),
                expectedCues=wanted, observedCues=played, toleranceSeconds=tolerance, durations=durations)


def read_check(path, check):
    if path is None:
        return dict(status="unavailable", reason="No evidence supplied")
    try:
        return check(json.loads(path.read_bytes()))
    except FileNotFoundError:
        return dict(status="unavailable", reason="Evidence file is missing", path=str(path))
    except (OSError, ValueError, TypeError, KeyError, OverflowError) as error:
        return dict(status="failed", reason=str(error), path=str(path))


def review(sequence, weights, audio):
    return {"sequence": read_check(sequence, check_sequence),
            "weights": read_check(weights, check_weights),
            "audio": read_check(audio, check_audio)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for kind in ("sequence", "weights", "audio"):
        parser.add_argument("--" + kind, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    result = review(args.sequence, args.weights, args.audio)
    args.output.write_text(json.dumps(result, indent=2, allow_nan=False) + "\n", encoding="utf-8")
    return 0 if all(check["status"] == "passed" for check in result.values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
