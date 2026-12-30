"""Deterministic key and orbit input for the same controller used in live play."""
from __future__ import annotations

import argparse
import json
from pathlib import Path

FPS = 60
WARMUP = 36
COUNT = 24 * FPS
# Seconds after preroll, yaw, pitch and arm length. Every camera change is a
# mouse delta or wheel input. Physics retains control of boom obstruction.
CAMERA = [
    (-.4, 0, 15, 8.2), (1.9, -9, 14, 7.5), (3.6, -3, 11, 7.9),
    (5.8, 7, 29, 8.5), (7.2, 16, 29, 7.2), (8.78, 116, 33, 6.55),
    (10.1, 62, 44, 11.2), (11.8, 44, 18, 7.9), (13.4, 8, 16, 7.5),
    (15.5, -26, 23, 7.5), (17.7, -79, 10, 5.6), (19.5, -122, 28, 5.8),
    (21.2, -151, 22, 7.4), (22.87, -171, 16, 7.55), (24., -132, 10, 8.95),
]
KEYS = {
    87: [(0, 6.75), (10.4, 17.), (18., 22.92)],  # W
    340: [(2.3, 5.1), (10.5, 15.2), (20.4, 22.6)],  # Shift
    32: [(7.23, 8.43)],  # Space
    69: [(11.52, 11.65)],  # E
    67: [(13.22, 16.33)],  # C
}


def frame(second):
    return WARMUP + round(second * FPS)


def straight_slide():
    """拉近镜头，在第一道沙脊前主动滑行，保持前进方向并越过沙脊。"""
    return [
        dict(frame=0, action="focus", focused=True),
        dict(frame=4, action="camera", x=0., y=104., scroll=5.6),
        dict(frame=WARMUP, action="key", key=87, down=True),
        dict(frame=62, action="key", key=67, down=True),
        dict(frame=167, action="key", key=67, down=False),
        dict(frame=frame(2.3), action="key", key=340, down=True),
        dict(frame=frame(5.1), action="key", key=340, down=False),
        dict(frame=frame(5.7), action="key", key=87, down=False),
    ]


def orbit(first, steps, yaw, pitch, zoom):
    previous = 0.
    for i in range(1, steps + 1):
        t = i / steps
        current = t * t * (3. - 2. * t)
        weight = current - previous
        previous = current
        yield dict(frame=first + i, action="camera", x=yaw * weight / .15,
                   y=pitch * weight / .15, scroll=zoom * weight * 2)


def footfalls():
    """走过坡面后停步，绕到侧前方观察同一排足迹自行回填。"""
    result = [
        dict(frame=0, action="focus", focused=True),
        dict(frame=3, action="camera", x=0., y=173., scroll=6.2),
        dict(frame=45, action="key", key=87, down=True),
        dict(frame=190, action="key", key=87, down=False),
    ]
    # Wait for braking to finish so orbiting cannot steer the last step.
    result.extend(orbit(196, 90, -115., 8., 1.45))
    return result


def actions():
    result = [dict(frame=0, action="focus", focused=True)]
    for key, spans in KEYS.items():
        for start, finish in spans:
            result.append(dict(frame=frame(start), action="key", key=key, down=True))
            result.append(dict(frame=frame(finish), action="key", key=key, down=False))
    for (start, x, y, r), (end, x1, y1, r1) in zip(CAMERA, CAMERA[1:]):
        first = frame(start)
        steps = frame(end) - first
        result.extend(a for a in orbit(first, steps, x1 - x, y1 - y, r - r1)
                      if a["frame"] < WARMUP + COUNT)
    return dict(schemaVersion=1, actions=sorted(result, key=lambda a: a["frame"]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    args.destination.write_text(json.dumps(actions(), indent=2) + "\n", encoding="utf-8")
