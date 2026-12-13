"""Aggregate completed startup probes. Reject mismatched settings and mixed builds."""
import argparse
import json
from pathlib import Path
import re
from statistics import median


def normalized(row):
    args = list(row["argv"][1:])
    for flag in ("--save-root", "--validation-endpoint", "--width", "--height"):
        args[args.index(flag) + 1] = "<sample>"
    return (args, row["projectSHA256"], row["profileSHA256"], row["ready"]["level"],
            row["pacing"]["maximumRate"], row["surface"], row.get("interaction"))


def pipeline_cache(events):
    """Keep loaded bytes and actual pipeline creation feedback independent."""
    cache = {"readState": "unknown"}
    for event in events:
        message = event["message"]
        if message.startswith("Pipeline cache unavailable"):
            cache["readState"] = "unavailable"
        if not message.startswith(("Pipeline cache loaded:", "Pipeline cache saved:")):
            continue
        fields = dict(re.findall(r"(\w+)=([\w-]+)", message))
        if message.startswith("Pipeline cache loaded:"):
            cache["readState"] = fields.get("state", "unknown")
            if "profile" in fields:
                cache["profile"] = fields["profile"]
            if "bytes" in fields:
                cache["loadedBytes"] = int(fields["bytes"])
        else:
            cache["writeState"] = fields.get("state", "unknown")
            if "bytes" in fields:
                cache["writtenBytes"] = int(fields["bytes"])
            for field in ("requests", "hits", "feedback"):
                if field in fields:
                    cache[field] = int(fields[field])
    return cache


def medians(samples):
    values = [sample["metrics"] for sample in samples]
    common = set.intersection(*(set(v) for v in values))
    return {key: round(median(v[key] for v in values), 3) for key in sorted(common)}


def metrics(row):
    ready = row["ready"]
    if not row.get("cleanExit") or len(row["clicks"]) != 10 or ready["loading"]:
        raise ValueError("Expected a successful launch and repeated interaction")
    first = row["clicks"][0]
    previous_ms = ready["ms"]
    for event in row["clicks"]:
        if not previous_ms <= event["startMs"] <= event["ackMs"] <= event["savedMs"]:
            raise ValueError("Invalid monotonic timing sequence")
        previous_ms = event["savedMs"]
        if (round(event["ackMs"] - event["startMs"], 3) != event["ackLatencyMs"]
                or round(event["savedMs"] - event["startMs"], 3) != event["persistLatencyMs"]):
            raise ValueError("Latency disagrees with timestamps")
    data = {
        "spawnedMs": row["spawnedMs"], "endpointMs": row["endpointMs"],
        "readyMs": ready["ms"], "readyFrame": ready["frame"],
        "firstAckMs": first["ackMs"], "firstSavedMs": first["savedMs"],
        "firstPostSaveFrame": first["stateFrame"],
        "firstAckLatencyMs": first["ackLatencyMs"], "firstPersistLatencyMs": first["persistLatencyMs"],
        "repeatAckLatencyMs": median(c["ackLatencyMs"] for c in row["clicks"][1:]),
        "repeatPersistLatencyMs": median(c["persistLatencyMs"] for c in row["clicks"][1:]),
    }
    for event in row["events"]:
        key = event["message"]
        if key == "Starting logical device":
            data["deviceStartMs"] = event["ms"]
        if key.startswith("Level committed: "):
            data["level." + key.split(": ", 1)[1]] = event["ms"]
    for i, view in enumerate(row["preparations"], 1):
        for key, value in view.items():
            data[f"pass{i}.{key}"] = value
    if "deviceStartMs" in data:
        data["deviceToReadyMs"] = data["readyMs"] - data["deviceStartMs"]
    return data


def aggregate(groups, repeats):
    result = {}
    settings = None
    expected = None
    paths = set()
    for name, rows in groups.items():
        by_size = {}
        builds = set()
        for file, row in rows:
            if not row.get("cleanExit"):
                raise ValueError(f"Incomplete sample {file}")
            if file in paths:
                raise ValueError(f"Repeated sample {file}")
            paths.add(file)
            if settings is None:
                settings = normalized(row)
            if normalized(row) != settings:
                raise ValueError(f"Launch settings changed in {file}")
            builds.add(row["playerSHA256"])
            dimensions = [int(row["argv"][row["argv"].index(key) + 1]) for key in ("--width", "--height")]
            if dimensions != row["sampling"]:
                raise ValueError("Observed and requested extents differ")
            size = "x".join(map(str, dimensions))
            by_size.setdefault(size, []).append({
                "file": file, "pid": row["pid"], "focused": row["pacing"]["focused"],
                "pipelineCache": pipeline_cache(row["events"]),
                "queryTimeouts": row["queryTimeouts"], "metrics": metrics(row),
            })
        if len(builds) != 1:
            raise ValueError(f"Require one Player identity per group: {name}")
        if expected is None:
            expected = set(by_size)
        if set(by_size) != expected:
            raise ValueError("All groups must include the same resolutions")
        result[name] = {"playerSHA256": builds.pop(), "extents": {}}
        for size, samples in by_size.items():
            if len(samples) != repeats:
                raise ValueError(f"{name} {size}: expected {repeats} samples, got {len(samples)}")
            states = {}
            for sample in samples:
                states.setdefault(sample["pipelineCache"]["readState"], []).append(sample)
            result[name]["extents"][size] = {
                "samples": samples,
                "median": medians(samples),
                "byPipelineCacheState": {
                    state: {"count": len(subset), "median": medians(subset)}
                    for state, subset in states.items()
                },
            }
    return {"settings": settings, "repeats": repeats, "groups": result}


def read_samples(folder):
    spec = json.loads((folder / "spec.json").read_bytes())
    action = {key: spec[key] for key in ("toggle", "slot", "original", "alternate")}
    rows = []
    for path in sorted(folder.glob("*/result.json")):
        row = json.loads(path.read_bytes())
        if row.setdefault("interaction", action) != action:
            raise ValueError(f"Interaction differs from group specification in {path}")
        rows.append((str(path.resolve()), row))
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", nargs="+", type=Path)
    parser.add_argument("--repeats", type=int, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    sources = {root.name: read_samples(root) for root in args.folders}
    if len(sources) != len(args.folders):
        raise ValueError("Each folder must have a distinct group name")
    report = aggregate(sources, args.repeats)
    with args.output.open("x", encoding="utf8") as output:
        json.dump(report, output, indent=2, ensure_ascii=False)
