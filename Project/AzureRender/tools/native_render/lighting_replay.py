"""Check one fixed-view, fixed-step AzurePlayer lighting capture and its animation trace."""
import argparse
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def positive(value):
    return type(value) in (float, int) and math.isfinite(value) and value > 0


def pose(frame, spec, times):
    """The base clip is implicit. Extra accessory layers are allowed."""
    matches = [a for a in frame["animations"] if a["node"] == spec["node"]]
    require(len(matches) == 1, "Expected one animated subject")
    base, = matches
    layers = base.get("layers", [])
    channels = {layer["id"]: layer for layer in layers}
    require(len(channels) == len(layers) and "base" not in channels, "Duplicate animation channel")
    channels["base"] = base
    active, signatures = True, {}
    for key, values in times.items():
        row = channels[key]
        require((key == "base" or positive(row["weight"])) and row["samples"], f"Missing contribution from {key}")
        contribution = []
        for sample in row["samples"]:
            weight = sample["weight"]
            require(math.isfinite(sample["time"]) and math.isfinite(weight) and weight >= 0,
                    f"Invalid sample on {key}")
            if weight == 0:
                continue
            if sample["clip"] in spec.get("inactiveClips", []):
                active = False
            else:
                contribution.append((sample["clip"], sample["time"]))
                if frame["frame"] >= spec["firstActiveFrame"]:
                    values.add(sample["time"])
        active &= bool(contribution)
        signatures[key] = tuple(sorted(contribution))
    return active, signatures


def review(runtime, capture, spec):
    require(type(spec["schemaVersion"]) is int and spec["schemaVersion"] == 1, "Unsupported replay specification")
    for key in ("frames", "firstActiveFrame"):
        require(type(spec[key]) is int, f"Expected an integer for {key}")
    for key in ("maxMeanStep", "maxChannelDelta", "minSwitchDelta"):
        require(type(spec[key]) in (float, int) and 0 <= spec[key] <= 255, f"Invalid {key}")
    require(spec["minSwitchDelta"] > 0, "Expected a visible lighting change")
    manifest = read(capture / "capture_manifest.json")
    trace = runtime["routeFrames"]
    count = spec["frames"]
    require(count == len(trace) == manifest["capturedFrames"] == manifest["renderedFrames"] and count > 1,
            "Incomplete route or capture")
    require(manifest["fps"] == spec["fps"] and positive(spec["fps"]), "Unexpected capture rate")
    require(not runtime["scriptErrors"] and not runtime["presentationErrors"], "Player errors")
    require([f.name for f in sorted(capture.glob("frame_*.png"))] ==
            [f"frame_{i:06}.png" for i in range(count)], "Non-contiguous PNG sequence")
    require(len({f["levelRevision"] for f in trace}) == 1, "Level reloaded")
    for key in ("levelReference", "camera", "target", "viewFovRadians"):
        require(all(f[key] == trace[0][key] for f in trace), f"Changed {key} during fixed-view replay")
    require(spec["regions"] and spec["layers"] and "base" not in spec["layers"], "Missing regions or layers")
    width, height = (manifest[key] for key in ("width", "height"))
    for x0, y0, x1, y1 in spec["regions"].values():
        require(all(type(v) is int for v in (x0, y0, x1, y1)), "Expected pixel coordinates")
        require(0 <= x0 < x1 <= width and 0 <= y0 < y1 <= height, "Region outside frame")
    times = {key: set() for key in ["base", *spec["layers"]]}
    require(len(times) == len(spec["layers"]) + 1, "Duplicate layer name")
    limit = spec.get("maxRepeatedSamples", count)
    require(type(limit) is int and limit >= 0, "Invalid repeated sample limit")
    prior, repeated, longest = {}, dict.fromkeys(times, 0), dict.fromkeys(times, 0)
    first, previous, switches, events, active, peaks = {}, {}, [], [], {}, {}
    previous_mean = None
    previous_name = None
    largest_mean_delta = 0.
    pairs = 0
    start = spec["firstActiveFrame"]
    require(1 <= start <= count, "Invalid blend interval")
    for i, sample in enumerate(trace):
        number = sample["frame"]
        name = sample["lightingVariant"]
        require(number == i + 1 and name, "Missing or out-of-order Player frame")
        require(not any(sample[k] for k in ("loading", "loadError", "scriptErrors", "presentationErrors")),
                f"Player error at frame {number}")
        playing, signatures = pose(sample, spec, times)
        if number >= start:
            require(playing, f"Missing active layer at frame {number}")
            active[name] = active.get(name, 0) + 1
            for key, signature in signatures.items():
                repeated[key] = repeated[key] + 1 if signature == prior.get(key) else 0
                longest[key] = max(longest[key], repeated[key])
                if repeated[key] == limit + 1:
                    events.append([number, "repeated samples", key])
            prior = signatures
        with Image.open(capture / f"frame_{i:06}.png") as image:
            require(image.size == (width, height), "Unexpected image size")
            rgb = np.asarray(image.convert("RGB"))
        mean = float(rgb.mean(axis=(0, 1)) @ [.2126, .7152, .0722])
        current = {key: rgb[y0:y1, x0:x1].astype(np.int16)
                   for key, (x0, y0, x1, y1) in spec["regions"].items()}
        if name != previous_name:
            switches.append([number, name])
            if previous:
                difference = max(float(np.abs(patch - previous[k]).mean()) for k, patch in current.items())
                if difference < spec["minSwitchDelta"]:
                    events.append([number, "unchanged lighting", difference])
        else:
            pairs += 1
            change = abs(mean - previous_mean)
            largest_mean_delta = max(change, largest_mean_delta)
            if change > spec["maxMeanStep"]:
                events.append([number, "frame luminance", change])
        # Anchor each region to its first appearance, including after a
        # round trip. Consecutive samples catch an oscillation about the anchor.
        anchor = first.setdefault(name, current)
        for k, patch in current.items():
            delta = int(np.abs(patch - anchor[k]).max())
            if name == previous_name:
                delta = max(delta, int(np.abs(patch - previous[k]).max()))
            peaks[k] = max(peaks.get(k, 0), delta)
            if delta > spec["maxChannelDelta"]:
                events.append([number, k, delta])
        previous_name, previous_mean, previous = name, mean, current
    require(switches == spec["transitions"] and len(first) > 1, "Unexpected transition schedule")
    require(active.keys() == first.keys() and pairs, "Missing settled lighting state")
    require(all(len(v) > 1 for v in times.values()), "Frozen animation sample times")
    return {"passed": not events, "events": events, "transitions": switches, "activeFrames": active,
            "samePeriodPairs": pairs, "peakChannelDelta": peaks, "peakMeanStep": largest_mean_delta,
            "sampleTimeCounts": {k: len(v) for k, v in times.items()}, "longestRepeat": longest}


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "capture", "spec"):
        cli.add_argument(name, type=Path)
    args = cli.parse_args()
    try:
        result = review(read(args.runtime), args.capture, read(args.spec))
    except (ValueError, KeyError, OSError, TypeError, OverflowError) as error:
        result = {"passed": False, "error": str(error)}
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return int(not result["passed"])


if __name__ == "__main__":
    raise SystemExit(main())
