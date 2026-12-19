"""Check the submitted leg pose against the Player's contact and motion reports."""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path

import numpy as np


def _unit(q):
    norm = np.linalg.norm(q)
    if not np.isfinite(norm) or norm < 1e-8:
        raise ValueError("Degenerate vector in gait trace")
    return np.asarray(q) / norm


def delta_degrees(a, b):
    """Local joint distance on SO(3), independent of quaternion sign."""
    if len(a) != 4 or len(b) != 4:
        raise ValueError("Expected a rotation quaternion")
    return math.degrees(2 * math.acos(min(1., abs(float(_unit(a) @ _unit(b))))))


def signed_bend(hip, knee, ankle, forward):
    """Positive flexion points toward the calibrated knee pole."""
    axis = _unit(ankle - hip)
    offset = knee - hip
    pole = offset - axis * (offset @ axis)
    radians = math.acos(np.clip(_unit(offset) @ _unit(ankle - knee), -1., 1.))
    return math.copysign(math.degrees(radians), pole @ forward)


def _matrix(values):
    a = np.asarray(values, dtype=np.float64)
    if a.shape != (16,) or not np.all(np.isfinite(a)):
        raise ValueError("Expected a finite column-major matrix")
    return a.reshape(4, 4).T


def _quantile(rows, column, percent):
    if not rows:
        raise ValueError("No comparable stance samples")
    return sorted(row[column] for row in rows)[math.ceil(len(rows) * percent / 100.) - 1]


def _summary(rows):
    adjacent = [r for r in rows if "delta" in r]
    planted = [r for r in adjacent if "slip" in r]
    if not adjacent or not planted:
        raise ValueError("Expected consecutive frames and planted contacts")
    worst = max(adjacent, key=lambda r: r["delta"])
    return {
        "frames": len(rows), "comparable": len(adjacent), "stancePairs": len(planted),
        "kneeDeltaMaxDeg": worst["delta"], "peakFrame": worst["frame"],
        "kneeDeltaP95Deg": _quantile(adjacent, "delta", 95),
        "minimumFlexionDeg": min(r["flexion"] for r in rows),
        "correctionP95Mm": _quantile(rows, "correction", 95),
        "correctionMaxMm": _quantile(rows, "correction", 100),
        "slipP95Mm": _quantile(planted, "slip", 95),
        "slipMaxMm": _quantile(planted, "slip", 100),
        "soleDisagreementMaxMm": _quantile(rows, "soleError", 100),
        "rotationDisagreementMaxDeg": _quantile(rows, "rotationError", 100),
    }


def observe(report, trace, graph, actor="hero"):
    """Measure every adjacent pair except scene reloads and root teleports."""
    legs = graph["footPlant"]["legs"]
    if len(legs) != 2 or report["presentationErrors"] or report["scriptErrors"]:
        raise ValueError("Expected a clean, two-leg presentation")
    rows = [[], []]
    previous = None
    for i, (state, frame) in enumerate(zip(report["routeFrames"], trace, strict=True)):
        if (frame["frame"] != i or state.get("loadError") or state.get("presentationErrors")
                or state.get("scriptErrors")):
            raise ValueError("Invalid frame sequence or failed level load")
        pose = frame["nodes"][actor]
        animation, = [x for x in state["animations"] if x["node"] == actor]
        if (pose["animation"]["clip"] != animation["clip"] or
                abs(pose["animation"]["seconds"] - animation["time"]) > 1e-6):
            raise ValueError("Raster trace and runtime are at different animation times")
        fp = animation["footPlant"]
        model = _matrix(pose["model"])
        if not np.allclose(model, _matrix(fp["model"]), atol=1e-5, rtol=0):
            raise ValueError("Pose and support were evaluated in different frames")
        joints = {j["name"]: j for j in pose["joints"]}
        overrides = {j["index"]: j["rotation"] for j in fp["bones"]}
        root = model[:3, 3]
        revision = state.get("levelRevision")
        continuous = (previous is not None and revision == previous[0]
                      and np.linalg.norm(previous[1] - root) <= .4)
        for side, (leg, foot) in enumerate(zip(legs, fp["feet"], strict=True)):
            hip, knee, ankle = (joints[name] for name in leg["joints"])
            a, b, c = [_matrix(j["world"]) for j in (hip, knee, ankle)]
            q = knee["localRotation"]
            sole = (c @ [*leg["sole"], 1.])[:3]
            values = dict(frame=i+1, q=q, planted=foot["planted"], sole=sole,
                          flexion=signed_bend(a[:3, 3], b[:3, 3], c[:3, 3], model[:3, 2]),
                          correction=math.dist(sole, foot["animatedSole"]) * 1000,
                          soleError=math.dist(sole, foot["sole"]) * 1000,
                          rotationError=delta_degrees(q, overrides.get(knee["index"], q)))
            if continuous:
                prior = rows[side][-1]
                values["delta"] = delta_degrees(q, prior["q"])
                if foot["planted"] and prior["planted"]:
                    values["slip"] = math.dist(sole, prior["sole"]) * 1000
            rows[side].append(values)
        previous = revision, root
    return {side: _summary(values) for side, values in zip(("left", "right"), rows)}


def check_route(result):
    """Contract for the 780-frame Atrium route with one reload."""
    for side in ("left", "right"):
        values = result[side]
        if values["frames"] != 780 or values["comparable"] != 778 or values["stancePairs"] < 250:
            raise ValueError(f"{side}: missing comparable or supported samples")
        if not all(math.isfinite(v) for v in values.values()):
            raise ValueError(f"{side}: non-finite measurement")
        if values["minimumFlexionDeg"] < 4:
            raise ValueError(f"{side}: knee extension")
        for key, ceiling in {
            "kneeDeltaMaxDeg": 13, "kneeDeltaP95Deg": 8,
            "slipMaxMm": 1, "correctionP95Mm": 70, "correctionMaxMm": 110,
            "soleDisagreementMaxMm": .1, "rotationDisagreementMaxDeg": .01,
        }.items():
            if values[key] > ceiling:
                raise ValueError(f"{side}: {key} exceeds {ceiling}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("trace", type=Path)
    parser.add_argument("graph", type=Path)
    parser.add_argument("--actor", default="hero")
    parser.add_argument("--check-route", action="store_true")
    args = parser.parse_args()
    with args.trace.open(encoding="utf-8") as stream:
        result = observe(json.loads(args.runtime.read_bytes()), map(json.loads, stream),
                         json.loads(args.graph.read_bytes()), args.actor)
    print(json.dumps(result, indent=2, allow_nan=False))
    if args.check_route:
        check_route(result)


if __name__ == "__main__":
    main()
