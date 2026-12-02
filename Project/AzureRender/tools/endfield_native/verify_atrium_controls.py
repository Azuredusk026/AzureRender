"""Check the rendered camera and the character on the recorded atrium input route."""
import argparse
import json
import math
import statistics
from pathlib import Path


def hero(frame):
    return next(c for c in frame["characters"] if c["node"] == "hero")


def planar(a, b):
    return [a[i] - b[i] for i in (0, 2)]


def cosine(a, b):
    return sum(x*y for x, y in zip(a, b)) / (math.hypot(*a) * math.hypot(*b))


def check(condition, message):
    if not condition:
        raise ValueError(message)


def verify_camera(frames):
    """Compare the final rendered view with actual motion, including the shoulder."""
    start, walked = frames[30], frames[110]
    follow = math.dist(start["target"], walked["target"])
    check(follow > 1.2, f"Rendered target only moved {follow:.4f} m during the walk")
    check(math.dist(walked["target"], hero(walked)["position"]) < 1.4,
          "Rendered target did not track the hero")
    before, after = frames[350], frames[380]
    orbit = math.dist(before["camera"], after["camera"])
    check(orbit > 1, f"Rendered camera only orbited {orbit:.4f} m")
    frame = frames[410]
    lens = planar(frame["target"], frame["camera"])
    movement = planar(hero(frame)["position"], hero(frames[400])["position"])
    alignment = cosine(lens, movement)
    check(alignment > .99, f"Forward input disagrees with the rendered view: {alignment}")
    lengths = [math.dist(f["camera"], f["target"]) for f in frames.values()]
    check(any(f["cameraObstructed"] for f in frames.values()) and min(lengths) < 3.8
          and math.dist(frames[440]["camera"], frames[440]["target"]) > 3.9
          and min(lengths) >= .04,
          "The rendered boom did not shorten and recover")
    return dict(targetWalkMeters=follow, orbitMeters=orbit, forwardCosine=alignment,
                renderedBoomMeters=[min(lengths), max(lengths)])


def verify(report):
    samples = report["routeFrames"]
    check(len(samples) == 780 and all(type(f.get("frame")) is int and f["frame"] == number
                                      for number, f in enumerate(samples, start=1)),
          "Expected 780 consecutive frames starting at 1")
    check(report.get("fixedSteps") in (len(samples) - 1, len(samples)),
          "Expected one simulation step per replay frame after initialization")
    check(report["replayedActions"] == 19, "Expected 19 replayed actions")
    frames = {f["frame"]: f for f in samples}
    camera = verify_camera(frames)
    check(not report["scriptErrors"] and not report["presentationErrors"] and
          all(not (f["scriptErrors"] or f["presentationErrors"] or f["loadError"])
              for f in frames.values()), "Player reported an error")

    def position(i):
        return hero(frames[i])["position"]

    def speed(i):
        return math.hypot(*planar(position(i), position(i-1))) * 60

    speeds = []
    for lo, hi, target, clip in [(100, 110, 1.2, 7), (185, 195, 3, 8)]:
        actual = statistics.median(speed(i) for i in range(lo, hi+1))
        check(abs(actual-target) < .002, f"Measured {actual} for clip {clip}")
        for i in range(lo, hi+1):
            animation = next(a for a in frames[i]["animations"] if a["node"] == "hero")
            check(any(s["clip"] == clip and s["weight"] > .999 for s in animation["samples"]),
                  f"Unexpected blend at frame {i}")
        speeds.append(actual)
    for i in range(305, 359):
        check(frames[i]["focused"] == (i >= 330) and speed(i) < .1 and
              hero(frames[i])["state"] == "idle", f"Focus recovery failed at {i}")
    check(position(295)[0] < position(280)[0] and position(110)[0] > position(30)[0],
          "Lateral input did not reverse actual motion")
    check(abs(hero(frames[110])["rotation"][1] - 90) < 1 and
          abs(hero(frames[410])["rotation"][1] + 112.5) < 1,
          "The hero did not turn toward the camera-relative heading")
    check([i for i in range(2, 781) if frames[i]["levelRevision"] != frames[i-1]["levelRevision"]]
          == [451], "Unexpected level reload")
    check(math.dist(position(530), [0, 1.0324135, 9]) < .0001 and hero(frames[530])["grounded"],
          "Reload did not restore the grounded spawn")
    check(all(hero(frames[i])["grounded"] for i in range(645, 681)), "Lost ground at the rail")
    check(5.95 < position(680)[2] < 6.8 and abs(position(680)[2]-position(645)[2]) < .1,
          f"Unexpected movement against rail: {position(645)}, {position(680)}")
    check(position(755)[2] > position(700)[2]+.8 and speed(780) < .01 and hero(frames[780])["grounded"],
          "Backward input or final stop failed")
    return dict(frames=len(frames), actions=report["replayedActions"], walkAndRunMps=speeds,
                camera=camera, blockedPosition=position(680), backedAwayPosition=position(755),
                spawn=position(530), finalPosition=position(780))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("runtime", type=Path)
    args = parser.parse_args()
    print(json.dumps(verify(json.loads(args.runtime.read_bytes())), indent=2))
