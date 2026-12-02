"""Measure the atrium character capsule against the captured portal pillars."""

import argparse
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from atrium_portal_pillars import SOURCE_FILE, captured_geometry
from verify_atrium_controls import check, hero
from verify_atrium_rail import segment_clearance

CAPSULE_RADIUS = 0.3


def measure(project, report, approach):
    frames = report["routeFrames"]
    check([frame["frame"] for frame in frames] == list(range(1, 146)), "Expected 145 consecutive frames")
    check(report["fixedSteps"] in (144, 145), "Expected fixed simulation steps")
    check(report["replayedActions"] == 4, "Expected the four approach actions")
    check(not (report["scriptErrors"] or report["presentationErrors"]), "Player reported an error")
    check(len({frame["levelRevision"] for frame in frames}) == 1, "The level restarted")
    check(all(not (frame["loadError"] or frame["scriptErrors"] or frame["presentationErrors"])
              for frame in frames), "A route frame reported an error")

    _, indices, world = captured_geometry(project / "content-back" / SOURCE_FILE)
    triangles = world[indices]
    first, second, third = np.moveaxis(triangles, 1, 0)
    normal = np.cross(second - first, third - first)
    lateral = abs(normal[:, 1]) < .5 * np.linalg.norm(normal, axis=1)
    triangles = triangles[lateral]
    bounds = triangles.min(axis=1), triangles.max(axis=1)
    rows = []
    for frame in frames:
        character = hero(frame)
        position = np.array(character["position"])
        distance = segment_clearance(position + [0, .3, 0], position + [0, 1.5, 0],
                                     triangles, bounds, .7)
        rows.append((frame["frame"], position, distance, character["grounded"]))
    check(all(row[3] for row in rows[24:]), "The character lost ground during the approach")
    lateral_index, lateral_expected = {"right": (2, 26), "front": (0, 6.5), "bypass": (0, 8.25)}[approach]
    check(max(abs(row[1][lateral_index] - lateral_expected) for row in rows) < .1,
          "The character left the selected approach lane")
    minimum = min(rows, key=lambda row: row[2])
    travelled = rows[0][1][0] - min(row[1][0] for row in rows) if approach == "right" else (
        max(row[1][2] for row in rows) - rows[0][1][2])
    return {"approach": approach, "frames": len(frames), "minimumAxisDistanceMeters": minimum[2],
            "minimumCapsuleClearanceMeters": minimum[2] - CAPSULE_RADIUS, "closestFrame": minimum[0],
            "closestPosition": minimum[1].tolist(), "travelMeters": float(travelled),
            "penetratingFrames": [row[0] for row in rows if row[2] < CAPSULE_RADIUS],
            "endPosition": rows[-1][1].tolist(), "finalGrounded": rows[-1][3]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("approach", choices=("right", "front", "bypass"))
    args = parser.parse_args()
    result = measure(args.project, json.loads(args.runtime.read_bytes()), args.approach)
    print(json.dumps(result, indent=2), flush=True)
    minimum_travel = {"right": .75, "front": 2.9, "bypass": 3.95}[args.approach]
    check(result["travelMeters"] >= minimum_travel, "The character did not complete the selected route")
    check(not result["penetratingFrames"], "The capsule entered the visible portal pillar")


if __name__ == "__main__":
    main()
