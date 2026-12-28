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
        layer_weight = 1 if key == "base" else row["weight"]
        require(type(layer_weight) in (int, float) and math.isfinite(layer_weight) and layer_weight >= 0,
                f"Invalid layer weight on {key}")
        require(row["samples"], f"Missing samples on {key}")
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
        active &= layer_weight > 0 and bool(contribution)
        signatures[key] = tuple(sorted(contribution))
    return active, signatures


def compare_animations(trace, reference, first_active):
    """Compare every animator at identical steps with a different lighting schedule."""
    other = reference["routeFrames"]
    require(len(other) >= len(trace), "Reference replay is shorter than the capture")
    require(not reference["scriptErrors"] and not reference["presentationErrors"], "Reference Player errors")
    different, settled, compared = 0, 0, 0
    for frame, control in zip(trace, other):
        n = frame["frame"]
        require(not any(control[k] for k in ("loading", "loadError", "scriptErrors", "presentationErrors")),
                f"Reference Player error at frame {n}")
        for key in ("frame", "levelReference", "levelRevision", "camera", "target", "viewFovRadians"):
            require(frame[key] == control[key], f"Reference {key} differs at frame {n}")
        require(control["lightingVariant"], f"Missing reference lighting at frame {n}")
        if frame["lightingVariant"] != control["lightingVariant"]:
            different += 1
            settled += n >= first_active
        # Node order is immaterial. Layer order, state, blend weights and the
        # complete set of clip samples on each node are part of the comparison.
        actors = {a["node"]: a for a in frame["animations"]}
        baseline = {a["node"]: a for a in control["animations"]}
        require(len(actors) == len(frame["animations"]) and len(baseline) == len(control["animations"]),
                f"Duplicate animator at frame {n}")
        require(actors.keys() == baseline.keys(), f"Animator set differs at frame {n}")
        for node, actor in actors.items():
            require(actor == baseline[node], f"Animation differs at frame {n} on {node}")
        compared += len(actors)
    require(settled, "Expected different lighting during active animation")
    return {"frames": len(trace), "differentLightingFrames": different,
            "differentLightingActiveFrames": settled, "animatorFrames": compared}


def neighborhood(values, radius, operation):
    """Separable square minimum/maximum, with no wrap between opposite edges."""
    for axis in (0, 1):
        result = values.copy()
        src = values.swapaxes(0, axis)
        dst = result.swapaxes(0, axis)
        for offset in range(1, min(radius + 1, len(src))):
            operation(dst[offset:], src[:-offset], out=dst[offset:])
            operation(dst[:-offset], src[offset:], out=dst[:-offset])
        values = result
    return values


class EdgeSurvey:
    """Find one-frame extrema even outside the hand-picked static regions."""

    def __init__(self, options, width, height):
        fields = {"radius", "threshold", "maxPixelsPerFrame"}
        require(isinstance(options, dict) and {"radius", "threshold"} <= options.keys() <= fields,
                "Expected edgeSurvey radius, threshold and optional maxPixelsPerFrame")
        self.radius = options["radius"]
        self.threshold = options["threshold"]
        self.budget = options.get("maxPixelsPerFrame", width * height)
        require(type(self.radius) is int and 0 <= self.radius < max(width, height), "Invalid edge radius")
        require(type(self.threshold) is int and 0 <= self.threshold < 255, "Invalid edge threshold")
        require(type(self.budget) is int and 0 <= self.budget <= width * height, "Invalid edge pixel budget")
        self.previous = self.middle = None
        self.rows = []

    def add(self, rgb, number, changed, events):
        if changed:
            self.previous = self.middle = None
        # Rounded BT.601 luma on display RGB. Signed storage avoids byte wrap on dark flashes.
        gray = ((rgb @ np.array([9798, 19235, 3735], np.int32) + 16384) >> 15).astype(np.int16)
        if self.previous is not None:
            high = neighborhood(np.maximum(self.previous, gray), self.radius, np.maximum)
            low = neighborhood(np.minimum(self.previous, gray), self.radius, np.minimum)
            delta = np.maximum(0, np.maximum(self.middle - high, low - self.middle))
            peak = int(delta.max())
            pixels = int(np.count_nonzero(delta > self.threshold))
            y, x = divmod(int(delta.argmax()), delta.shape[1]) if peak else (0, 0)
            self.rows.append({"frame": number - 1, "candidatePixels": pixels, "peakExcursion": peak,
                              "firstPeak": [x, y] if peak else None})
            if pixels > self.budget:
                events.append([number - 1, "edge candidates", pixels])
        self.previous, self.middle = self.middle, gray

    def report(self, start):
        require(self.rows, "No same-period three-frame samples")
        # All three samples have to be past the blend boundary.
        active = [row for row in self.rows if row["frame"] - 1 >= start]
        return {"radius": self.radius, "threshold": self.threshold, "triples": len(self.rows),
                "activeTriples": len(active), "candidatePixels": sum(r["candidatePixels"] for r in self.rows),
                "activeCandidatePixels": sum(r["candidatePixels"] for r in active),
                "peakExcursion": max(r["peakExcursion"] for r in self.rows), "frames": self.rows}


def review(runtime, capture, spec, reference=None):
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
    edges = EdgeSurvey(spec["edgeSurvey"], width, height) if "edgeSurvey" in spec else None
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
        if edges is not None:
            edges.add(rgb, number, name != previous_name, events)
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
    result = {"passed": not events, "events": events, "transitions": switches, "activeFrames": active,
              "samePeriodPairs": pairs, "peakChannelDelta": peaks, "peakMeanStep": largest_mean_delta,
              "sampleTimeCounts": {k: len(v) for k, v in times.items()}, "longestRepeat": longest}
    if edges is not None:
        result["edgeSurvey"] = edges.report(start)
    if reference is not None:
        result["animationComparison"] = compare_animations(trace, reference, start)
    return result


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("runtime", "capture", "spec"):
        cli.add_argument(name, type=Path)
    cli.add_argument("--reference-runtime", type=Path,
                     help="Same scene and fixed steps, different lighting schedule. Compare every animator.")
    args = cli.parse_args()
    try:
        reference = read(args.reference_runtime) if args.reference_runtime else None
        if args.reference_runtime:
            require(isinstance(reference, dict), "Invalid reference runtime report")
        result = review(read(args.runtime), args.capture, read(args.spec), reference)
    except (ValueError, KeyError, OSError, TypeError, OverflowError) as error:
        result = {"passed": False, "error": str(error)}
    print(json.dumps(result, ensure_ascii=False, indent=2))
    return int(not result["passed"])


if __name__ == "__main__":
    raise SystemExit(main())
