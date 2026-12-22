"""Audit the 1080p30 ocean films and their source clips."""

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
LAYOUTS = {
    "nine": tuple((name, LENGTH) for name in SHOTS),
    "five": (("dawn", 249), ("beams", 288), ("buoy", 258),
             ("coast", 378), ("sunset", 339)),
    "sea": (("dawn", 249), ("beams", 288), ("buoy", 258), ("sunset", 339)),
}


def timeline(layout):
    start = 0
    for name, length in LAYOUTS[layout]:
        yield name, start, start + length - 1
        start += length - DISSOLVE
    if start + DISSOLVE != (1080 if layout == "sea" else FRAMES):
        raise ValueError("Unexpected edit duration")


def thumbnail(image):
    return cv2.resize(image, (240, 135), interpolation=cv2.INTER_AREA).astype(np.float32)


def overlap(path, offset, length):
    capture = cv2.VideoCapture(str(path))
    try:
        if (not capture.isOpened() or capture.get(cv2.CAP_PROP_FRAME_COUNT) != length
                or abs(capture.get(cv2.CAP_PROP_FPS) - 30.) > .01
                or not capture.set(cv2.CAP_PROP_POS_FRAMES, offset)):
            raise ValueError(f"Invalid source clip {path}")
        result = []
        for _ in range(DISSOLVE):
            ok, frame = capture.read()
            if not ok or frame.shape[:2] != (1080, 1920):
                raise ValueError(f"Missing overlap in {path}")
            result.append(thumbnail(frame))
        return np.stack(result)
    finally:
        capture.release()


def check_fade(before, after, actual):
    # xfade starts at the outgoing frame, then advances 1/18 per frame.
    phase = np.arange(DISSOLVE, dtype=np.float32) / DISSOLVE
    expected = before + (after - before) * phase[:, None, None, None]
    errors = np.abs(actual - expected).mean(axis=(1, 2, 3))
    if not np.isfinite(errors).all() or errors.max() > 4.:
        raise ValueError(f"Dissolve mismatch at offset {int(errors.argmax())}: {errors.max():.3f}")
    return float(errors.max())


def inspect(video, layout="nine", clips=None):
    shots = list(timeline(layout))
    total = shots[-1][2] + 1
    if clips is not None and len(clips) != len(shots):
        raise ValueError("Provide one clip per shot, in edit order")
    cuts = {start + k for _, start, _ in shots[1:] for k in range(DISSOLVE)}
    samples = {}
    capture = cv2.VideoCapture(str(video))
    previous = None
    differences = []
    try:
        rate = capture.get(cv2.CAP_PROP_FPS)
        if not capture.isOpened() or not np.isfinite(rate) or abs(rate - 30.) > .01:
            raise ValueError("Expected 30 fps")
        for i in range(total):
            ok, image = capture.read()
            if not ok or image.shape[:2] != (1080, 1920):
                raise ValueError(f"Missing or invalid 1080p frame {i}")
            if clips is not None and i in cuts:
                samples[i] = thumbnail(image)
            current = cv2.cvtColor(image[:540], cv2.COLOR_BGR2GRAY)
            if previous is not None:
                differences.append(cv2.mean(cv2.absdiff(current, previous))[0])
            previous = current
        if capture.read()[0]:
            raise ValueError(f"Unexpected frames after {total}")
    finally:
        capture.release()

    report = {}
    for i, (name, start, last) in enumerate(shots):
        # Avoid the overlap and the final fade. Difference index k means k -> k+1.
        low = start + DISSOLVE
        high = min(last - DISSOLVE, total - 21)
        peak = max(differences[low:high])
        if name in ("dawn", "sunrise", "beams", "noon", "sunset", "dusk") and peak >= 6.:
            raise ValueError(f"Sky flash in {name}: {peak:.4f}")
        report[name] = dict(first=start, last=last, steadyPeak=peak)
        if name in ("breaker", "buoy", "dawn") or (layout in ("five", "sea") and name == "beams"):
            report[name]["motion"] = scan(video, low, high, (96, 550, 1728, 512))["summary"]
        if i and clips is not None:
            _, prev_start, prev_last = shots[i - 1]
            before = overlap(clips[i-1], start - prev_start, prev_last - prev_start + 1)
            after = overlap(clips[i], 0, last - start + 1)
            actual = np.stack([samples[start + k] for k in range(DISSOLVE)])
            report[name]["dissolvePeakError"] = check_fade(before, after, actual)
    if max(differences) >= 20.:
        raise ValueError(f"Abrupt upper-frame transition at {int(np.argmax(differences))}")
    return dict(layout=layout, frames=total, maxDelta=max(differences), shots=report,
                dissolveFrames=DISSOLVE, comparedClips=clips is not None)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("movie", type=Path)
    parser.add_argument("--layout", choices=LAYOUTS, default="nine")
    parser.add_argument("--clips", type=Path, nargs="+", help="Check dissolves against ordered source clips")
    args = parser.parse_args()
    print(json.dumps(inspect(args.movie, args.layout, args.clips), indent=2, allow_nan=False))
