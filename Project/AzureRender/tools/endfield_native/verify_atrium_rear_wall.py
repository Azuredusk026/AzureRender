"""Check capsule clearance at the rear portal and movement through its opening."""

import argparse
import json
from pathlib import Path

from verify_atrium_controls import check, hero


FRONT_Z = 32.6913
CAPSULE_RADIUS = 0.3
MINIMUM_TRAVEL_TO_WALL = 2.0


def measure(report, approach):
    frames = report["routeFrames"]
    check([frame["frame"] for frame in frames] == list(range(1, 146)),
          "Expected 145 consecutive route frames")
    check(report.get("fixedSteps") in (144, 145), "Expected consecutive fixed simulation steps")
    check(report["replayedActions"] == 4, "Expected four replay actions")
    check(not (report["scriptErrors"] or report["presentationErrors"]), "Player reported an error")
    check(all(not (f["loadError"] or f["scriptErrors"] or f["presentationErrors"]) for f in frames),
          "A route frame reported an error")
    check(len({f["levelRevision"] for f in frames}) == 1, "The level restarted during the approach")

    characters = [hero(f) for f in frames]
    check(all(character["grounded"] for character in characters[24:]),
          "The character lost ground after starting the approach")
    positions = [c["position"] for c in characters]
    lane_x = {"left": -5.25, "right": 5.25, "opening": 0}[approach]
    check(max(abs(position[0] - lane_x) for position in positions) < .08,
          "The character left the selected approach lane")
    maximum_z = max(position[2] for position in positions)
    return {
        "approach": approach,
        "frames": len(frames),
        "entrancePlaneZMeters": FRONT_Z,
        "maximumZMeters": maximum_z,
        "capsuleLeadingEdgeClearanceMeters": FRONT_Z - maximum_z - CAPSULE_RADIUS,
        "framesPastWallPlane": [frame["frame"] for frame, position in zip(frames, positions, strict=True)
                                 if position[2] > FRONT_Z],
        "groundedFrames": sum(character["grounded"] for character in characters),
        "finalPosition": positions[-1],
        "finalGrounded": characters[-1]["grounded"],
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    parser.add_argument("approach", choices=("left", "right", "opening"))
    args = parser.parse_args()
    result = measure(json.loads(args.runtime.read_bytes()), args.approach)
    print(json.dumps(result, indent=2), flush=True)
    check(result["finalGrounded"], "The character did not finish grounded")
    if args.approach == "opening":
        check(result["finalPosition"][2] >= 33.3, "The central opening did not let the character through")
    else:
        check(result["maximumZMeters"] >= 30.138 + MINIMUM_TRAVEL_TO_WALL,
              "The character did not reach the measured wall")
        check(result["capsuleLeadingEdgeClearanceMeters"] >= 0,
              "The character capsule crossed the opaque wall plane")


if __name__ == "__main__":
    main()
