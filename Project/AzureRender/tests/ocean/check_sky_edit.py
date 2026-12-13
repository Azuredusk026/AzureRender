"""Audit the nine locked shots and the waterline/crest passages of the 48 s film."""

import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from check_showcase_motion import scan


SHOTS = ("sunrise", "beams", "noon", "offshore", "breaker", "buoy", "coast", "sunset", "dusk")
LENGTH, DISSOLVE = 176, 18
STRIDE = LENGTH - DISSOLVE
FRAMES = STRIDE * len(SHOTS) + DISSOLVE


def inspect(video):
    capture = cv2.VideoCapture(str(video))
    previous = None
    differences = []
    try:
        rate = capture.get(cv2.CAP_PROP_FPS)
        if not capture.isOpened() or not np.isfinite(rate) or abs(rate - 30.) > .01:
            raise ValueError("Expected 30 fps")
        for i in range(FRAMES):
            ok, image = capture.read()
            if not ok or image.shape[:2] != (1080, 1920):
                raise ValueError(f"Missing or invalid 1080p frame {i}")
            current = cv2.cvtColor(image[:540], cv2.COLOR_BGR2GRAY)
            if previous is not None:
                differences.append(cv2.mean(cv2.absdiff(current, previous))[0])
            previous = current
        if capture.read()[0]:
            raise ValueError(f"Unexpected frames after {FRAMES}")
    finally:
        capture.release()

    report = {}
    for i, name in enumerate(SHOTS):
        start = i * STRIDE
        # Avoid the overlap and the final fade. Difference index k means k -> k+1.
        low = start + DISSOLVE
        high = min(start + STRIDE - 1, FRAMES - 21)
        peak = max(differences[low:high])
        if name in ("sunrise", "beams", "noon", "sunset", "dusk") and peak >= 6.:
            raise ValueError(f"Sky flash in {name}: {peak:.4f}")
        report[name] = dict(first=start, last=start + LENGTH - 1, steadyPeak=peak)
        if name in ("breaker", "buoy"):
            report[name]["motion"] = scan(video, low, high, (96, 550, 1728, 512))["summary"]
    if max(differences) >= 20.:
        raise ValueError(f"Abrupt upper-frame transition at {int(np.argmax(differences))}")
    return dict(frames=FRAMES, maxDelta=max(differences), shots=report)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("movie", type=Path)
    print(json.dumps(inspect(parser.parse_args().movie), indent=2, allow_nan=False))
