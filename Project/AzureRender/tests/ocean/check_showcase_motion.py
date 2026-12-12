"""Compare the two foreground passages of a 1080p30 ocean showcase."""

import argparse
import json
from pathlib import Path

import cv2
import numpy as np


# Inclusive, zero-based frames and the crop below the horizon (x,y,w,h).
PASSAGES = {
    "wave": (390, 450, (96, 550, 1728, 512)),
    "buoy": (1350, 1439, (96, 550, 1728, 512)),
}


def directionality(gray):
    """Count aligned 64-pixel tiles, including shaded, textured wave faces."""
    height, width = gray.shape

    def tiles(array):
        return array.reshape(height // 64, 64, width // 64, 64)

    g = gray.astype(np.float32)
    mask = tiles(g).std(axis=(1, 3)) > 10
    smooth = cv2.GaussianBlur(g, (7, 7), 1.65)
    dx = cv2.Sobel(smooth, cv2.CV_32F, 1, 0)
    dy = cv2.Sobel(smooth, cv2.CV_32F, 0, 1)
    xx, yy, xy = (tiles(a).mean(axis=(1, 3)) for a in (dx*dx, dy*dy, dx*dy))
    coherence = np.hypot(xx - yy, 2 * xy) / (xx + yy + 1.e-5)
    return mask, mask & (coherence > .75)


def scan(video, first, last, crop):
    cap = cv2.VideoCapture(str(video))
    x, y, w, h = crop
    rows = []
    previous = None
    try:
        if not cap.isOpened() or abs(cap.get(cv2.CAP_PROP_FPS) - 30) > .01:
            raise ValueError(f"Expected a 30 fps video: {video}")
        if not cap.set(cv2.CAP_PROP_POS_FRAMES, first):
            raise ValueError(f"Could not seek to frame {first}")
        for i in range(first, last + 1):
            ok, frame = cap.read()
            if not ok or frame.shape[:2] != (1080, 1920):
                raise ValueError(f"Missing or invalid 1080p frame {i}")
            gray = cv2.cvtColor(frame[y:y+h, x:x+w], cv2.COLOR_BGR2GRAY)
            mask, aligned = directionality(gray)
            persistent = int((aligned & previous).sum()) if previous is not None else 0
            previous = aligned
            rows.append(dict(frame=i, textured=int(mask.sum()), aligned=int(aligned.sum()),
                             persistent=persistent, bright=int((gray > 155).sum())))
    finally:
        cap.release()
    summary = {k: sum(r[k] for r in rows) for k in ("textured", "aligned", "persistent", "bright")}
    if not summary["textured"] or not summary["bright"]:
        raise ValueError(f"No measurable wave texture or highlights: {video}")
    summary["ratio"] = summary["aligned"] / summary["textured"]
    return dict(summary=summary, samples=rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    report = {}
    for name, spec in PASSAGES.items():
        original = scan(args.baseline, *spec)
        actual = scan(args.candidate, *spec)
        # Persistence is screen-space occupancy, not tracked particle motion.
        passed = all(actual["summary"][k] < original["summary"][k]
                     for k in ("ratio", "persistent"))
        report[name] = dict(baseline=original, candidate=actual, passed=passed)
    print(json.dumps(report, indent=2, allow_nan=False))
    return 0 if all(r["passed"] for r in report.values()) else 1


if __name__ == "__main__":
    raise SystemExit(main())
