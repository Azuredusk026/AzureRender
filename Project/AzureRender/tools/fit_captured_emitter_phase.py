"""Emit an RFC 6902 level patch for an emitter with a measured startup phase."""
import argparse
import hashlib
import json
import math
import statistics
from pathlib import Path


def unique(rows, field, value):
    matches = [(i, row) for i, row in enumerate(rows) if row[field] == value]
    if len(matches) != 1:
        raise ValueError(f"Expected one record with {field}={value}")
    return matches[0]


def fit_phase(instances, emitter, tolerance):
    interval = emitter["timing"]["wall_emission_interval"]
    if not math.isfinite(interval) or interval <= 0:
        raise ValueError("Invalid emission interval")
    if not math.isfinite(tolerance) or not 0 <= tolerance < interval / 2:
        raise ValueError("Invalid phase residual tolerance")
    phases = []
    seen = set()
    for instance in instances:
        match = instance["best"]
        if match["identity"] != emitter["identity"]:
            continue
        key = (instance["event"], instance["instance"])
        if key in seen:
            raise ValueError("Duplicate source instance")
        seen.add(key)
        age, speed = match["age"], match["simulationSpeed"]
        if not math.isfinite(age) or age < 0 or not math.isfinite(speed) or speed <= 0:
            raise ValueError("Invalid source clock")
        phases.append((age / speed) % interval)
    if len(phases) < 2:
        raise ValueError("Expected at least two matched instances")
    phases.sort()
    # Cut at the largest empty arc, so samples straddling zero remain neighbors.
    gaps = [b - a for a, b in zip(phases, phases[1:] + [phases[0] + interval])]
    start = (gaps.index(max(gaps)) + 1) % len(phases)
    unwrapped = phases[start:] + [phase + interval for phase in phases[:start]]
    center = statistics.median(unwrapped)
    residual = max(abs(value - center) for value in unwrapped)
    if residual > tolerance or unwrapped[-1] - unwrapped[0] >= interval / 2:
        raise ValueError(f"Inconsistent phase residual ({residual:.6g} seconds)")
    phase = center % interval
    if phase > 600:
        raise ValueError("Phase exceeds the animator startTime range")
    return phase


def make_patch(level, emitter, node_id, phase):
    index, node = unique(level["nodes"], "id", node_id)
    resource_index, resource = unique(level["resources"], "id", node["resourceId"])
    if resource["asset"].rsplit("/", 1)[-1] != emitter["file"]:
        raise ValueError("Node references a different emitter clip")
    animator = node["components"]["azure.animator"]["data"]
    if "startTime" in animator:
        raise ValueError("Animator already declares a start time")
    path = f"/nodes/{index}"
    data = path + "/components/azure.animator/data"
    return [
        {"op": "test", "path": path + "/id", "value": node_id},
        {"op": "test", "path": path + "/resourceId", "value": node["resourceId"]},
        {"op": "test", "path": f"/resources/{resource_index}", "value": resource},
        {"op": "test", "path": data, "value": animator},
        {"op": "add", "path": data + "/startTime", "value": phase},
    ]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--level", type=Path, required=True)
    parser.add_argument("--batch", type=Path, required=True, help="Captured spline conversion receipt")
    parser.add_argument("--matches", type=Path, required=True, help="Measured instance-to-path fits")
    parser.add_argument("--node", required=True)
    parser.add_argument("--emitter", required=True)
    parser.add_argument("--max-error-seconds", type=float, required=True)
    args = parser.parse_args()
    try:
        batch = json.loads(args.batch.read_bytes())
        _, emitter = unique(batch["emitters"], "name", args.emitter)
        filename = emitter["file"]
        if Path(filename).name != filename:
            raise ValueError("Expected a local clip filename")
        with args.batch.with_name(filename).open("rb") as clip:
            if hashlib.file_digest(clip, "sha256").hexdigest() != emitter["sha256"]:
                raise ValueError("Converted clip digest mismatch")
        matches = json.loads(args.matches.read_bytes())
        phase = fit_phase(matches["instances"], emitter, args.max_error_seconds)
        patch = make_patch(json.loads(args.level.read_bytes()), emitter, args.node, phase)
        print(json.dumps(patch, indent=2))
    except (OSError, ValueError, KeyError, TypeError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
