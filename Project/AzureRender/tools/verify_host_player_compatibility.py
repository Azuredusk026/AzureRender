"""Compare fixed-step Player and native host compatibility receipts."""

import argparse
import json
from pathlib import Path


ROUTE_COUNTERS = ("fixedSteps", "replayedActions", "replayDelayedFrames", "levelRevision", "scene")
ROUTE_FIELDS = (
    "camera", "target", "cameraObstructed", "characters", "animations", "focused",
    "rigidBodies", "interactionTarget", "tasks", "audioStarts", "checkpointActivated",
    "collectibles", "doorOpen", "levelReference", "levelRevision", "loadError", "loading",
    "scriptErrors", "presentationErrors",
)
HOSTS = ("center", "editor", "player", "packaged-player")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def read(path):
    return json.loads(path.read_bytes())


def route(reference, candidate):
    for label, report in (("reference", reference), ("candidate", candidate)):
        frames = report["routeFrames"]
        numbers = [frame["frame"] for frame in frames]
        require(bool(numbers) and numbers == list(range(numbers[0], numbers[0] + len(numbers))),
                f"{label} frame order is incomplete or reordered")
        require(report["fixedSteps"] in (len(frames) - 1, len(frames)),
                f"{label} is not a fixed-step 60 Hz route")
        require(report["replayedActions"] > 0 and not report["replayDelayedFrames"],
                f"{label} did not consume the scheduled inputs")
        require(not (report["presentationErrors"] or report["scriptErrors"]),
                f"{label} reported runtime errors")
        require(all(not (frame["loadError"] or frame["scriptErrors"] or frame["presentationErrors"])
                    for frame in frames), f"{label} reported frame errors")

    for key in ROUTE_COUNTERS:
        require(reference[key] == candidate[key], f"Route {key} changed")
    before, after = reference["routeFrames"], candidate["routeFrames"]
    require(len(before) == len(after), "Route frame count changed")
    for left, right in zip(before, after, strict=True):
        require(left["frame"] == right["frame"], "Route frame order changed")
        for key in ROUTE_FIELDS:
            require(left[key] == right[key], f"Frame {left['frame']} {key} changed")
    return {"frames": len(after), "fixedSteps": candidate["fixedSteps"], "actions": candidate["replayedActions"]}


def focus(reference, candidate):
    counts = {}
    for host in ("player", "editor"):
        states = reference["states"][host]
        require(bool(states) and states == candidate["states"][host],
                f"{host} focus and reopen checkpoints changed")
        counts[host] = len(states)
    return counts


def titles(reference, candidate):
    for label, receipt in (("reference", reference), ("candidate", candidate)):
        for host in HOSTS:
            observed = receipt[host]
            require(observed["exitCode"] == 0 and observed["titles"]
                    and all(title == "AzureRender" for title in observed["titles"]),
                    f"{label} {host} window title or exit changed")
    return {"title": "AzureRender", "hosts": HOSTS}


def reopen(reference, candidate):
    before, after = reference["replay"], candidate["replay"]
    compared = before["statesCompared"]
    require(bool(compared) and all(count == 0 for count in compared.values())
            and compared == after["statesCompared"], "Reopen route reported state differences")
    require(before["reopen"] == after["reopen"] and after["reopen"]["grounded"],
            "Reopened actor state changed")
    return {"comparedFields": sorted(compared), "actor": after["reopen"]["node"]}


def release_log(reference, candidate):
    for label, log in (("reference", reference), ("candidate", candidate)):
        require("Allocator after unload: buffers=0 images=0" in log,
                f"{label} did not verify allocator release")
        require(not any(token in log for token in ("VUID-", "SYNC-HAZARD", "Validation Error")),
                f"{label} reported Vulkan validation errors")
    return {"liveBuffers": 0, "liveImages": 0}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    checks = {"route": route, "focus": focus, "titles": titles, "reopen": reopen, "release-log": release_log}
    for name in checks:
        parser.add_argument(f"--{name}", nargs=2, type=Path, metavar=("BASELINE", "CANDIDATE"))
    args = vars(parser.parse_args())
    results = {}
    try:
        for name, compare in checks.items():
            paths = args[name.replace("-", "_")]
            if paths:
                inputs = (path.read_text(encoding="utf-8") if name == "release-log" else read(path)
                          for path in paths)
                results[name] = compare(*inputs)
        require(bool(results), "Specify at least one comparison")
    except (ValueError, TypeError, KeyError, OSError) as error:
        parser.error(str(error))
    print(json.dumps(results, indent=2))


if __name__ == "__main__":
    main()
