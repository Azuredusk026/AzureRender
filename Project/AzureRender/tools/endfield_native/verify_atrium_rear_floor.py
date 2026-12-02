"""Check the Player's centre route across the rear corridor floor."""

import argparse
import json
from pathlib import Path

from verify_atrium_controls import check, hero


FLOOR_ENTRY_Z = 34.1
MINIMUM_FOOT_Y = 0.896
MINIMUM_DESTINATION_Z = 39.0


def measure(report):
    frames = report["routeFrames"]
    check([frame["frame"] for frame in frames] == list(range(1, 721)),
          "Expected 720 consecutive frames starting at 1")
    check(report.get("fixedSteps") in (len(frames) - 1, len(frames)),
          "Expected one simulation step per replay frame after initialization")
    check(report["replayedActions"] == 4, "Expected four replayed actions")
    check(not (report["scriptErrors"] or report["presentationErrors"]), "Player reported an error")
    check(all(not (frame["loadError"] or frame["scriptErrors"] or frame["presentationErrors"])
              for frame in frames), "A replay frame reported an error")

    route = []
    restarts = [current["frame"] for previous, current in zip(frames[:-1], frames[1:], strict=True)
                if current["levelRevision"] != previous["levelRevision"]]
    for frame in frames:
        character = hero(frame)
        route.append((frame["frame"], character["position"], character["grounded"]))

    corridor = [(frame, p, grounded) for frame, p, grounded in route
                if abs(p[0]) < 0.5 and p[2] >= FLOOR_ENTRY_Z]
    check(corridor, "The replay did not reach the corridor floor")
    below = [frame for frame, p, _ in corridor if p[1] < MINIMUM_FOOT_Y]
    last_frame, final_position, final_grounded = route[-1]
    return dict(
        firstCorridorFrame=corridor[0][0],
        framesPastFloorEntry=len(corridor),
        firstBelowFloorFrame=below[0] if below else None,
        belowFloorFrames=len(below),
        minimumFootYMeters=min(p[1] for _, p, _ in corridor),
        maximumZMeters=max(p[2] for _, p, _ in corridor),
        levelRevisionsChangedAt=restarts,
        lastFrame=last_frame,
        finalPosition=final_position,
        finalGrounded=final_grounded,
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    args = parser.parse_args()
    result = measure(json.loads(args.runtime.read_bytes()))
    print(json.dumps(result, indent=2), flush=True)
    check(not result["belowFloorFrames"], "The character crossed below the corridor floor")
    check(not result["levelRevisionsChangedAt"], "The level restarted on the rear corridor route")
    check(result["finalGrounded"] and result["finalPosition"][2] >= MINIMUM_DESTINATION_Z,
          "The character did not reach a grounded stop in the rear corridor")


if __name__ == "__main__":
    main()
