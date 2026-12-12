"""Locate aligned, textured highlights in a video for side-by-side inspection."""

import argparse
import json
from pathlib import Path

import cv2
import numpy as np


def measure(gray, block=64):
    """Return selected tile counts and structure tensor coherence in [0, 1]."""
    if gray.ndim != 2 or gray.dtype != np.uint8:
        raise ValueError("Expected a single 8-bit luminance channel")
    height, width = gray.shape
    if block < 8 or not width or not height or height % block or width % block:
        raise ValueError("Crop must consist of whole tiles at least 8 pixels wide")

    def tiles(image):
        return image.reshape(height // block, block, width // block, block)

    g = gray.astype(np.float32)
    bright = tiles(g > 155).mean(axis=(1, 3)) > .36
    selected = bright & (tiles(g).std(axis=(1, 3)) > 10)
    count = int(selected.sum())
    if not count:
        return {"tiles": 0, "aligned": 0, "mean": None}
    smooth = cv2.GaussianBlur(g, (7, 7), 1.65)
    dx = cv2.Sobel(smooth, cv2.CV_32F, 1, 0)
    dy = cv2.Sobel(smooth, cv2.CV_32F, 0, 1)
    xx, yy, xy = (tiles(x).mean(axis=(1, 3))[selected] for x in (dx*dx, dy*dy, dx*dy))
    # Eigenvalue gap divided by the trace. Orientation does not affect the score.
    coherence = np.hypot(xx - yy, 2 * xy) / (xx + yy + 1.e-5)
    return {"tiles": count, "aligned": int((coherence > .75).sum()),
            "mean": float(coherence.mean())}


def scan(video, roi, frames, block):
    x, y, width, height = roi
    if min(x, y) < 0 or min(width, height, frames) < 1:
        raise ValueError("Expected a positive crop extent and frame count")
    capture = cv2.VideoCapture(str(video))
    rows = []
    try:
        if not capture.isOpened():
            raise ValueError(f"Cannot open {video}")
        fps = capture.get(cv2.CAP_PROP_FPS)
        for index in range(frames):
            ok, frame = capture.read()
            if not ok:
                raise ValueError(f"Missing frame {index} of {frames}")
            if y + height > frame.shape[0] or x + width > frame.shape[1]:
                raise ValueError("Crop extends beyond the decoded frame")
            gray = cv2.cvtColor(frame[y:y+height, x:x+width], cv2.COLOR_BGR2GRAY)
            rows.append({"frame": index, **measure(gray, block)})
    finally:
        capture.release()
    return {"fps": fps, "roi": roi, "block": block, "frames": frames,
            "tiles": sum(r["tiles"] for r in rows), "aligned": sum(r["aligned"] for r in rows),
            "peak": max(rows, key=lambda r: r["aligned"]), "samples": rows}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path)
    parser.add_argument("--roi", type=int, nargs=4, required=True, metavar=("X", "Y", "WIDTH", "HEIGHT"))
    parser.add_argument("--frames", type=int, required=True)
    parser.add_argument("--block", type=int, default=64)
    args = parser.parse_args()
    print(json.dumps(scan(args.video, args.roi, args.frames, args.block), allow_nan=False))
