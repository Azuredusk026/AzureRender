"""Check the centered cloud occlusion probe and an unobstructed solar control."""

import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def luma(path):
    with Image.open(path) as image:
        if image.size != (1920, 1080):
            raise ValueError(f"Expected a 1920 by 1080 screenshot: {path}")
        return np.asarray(image.convert("RGB"), dtype=np.float32) @ np.array([.2126, .7152, .0722])


def inspect(reference, covered, clear):
    # The reference uses the same fixed camera and sun through a thick bank.
    # Restrict the search to that bank to exclude the water reflection.
    y, x = np.nonzero(reference[130:200, 980:1060] > 245.)
    if len(x) < 25:
        raise ValueError("Missing reference disk in the cloud probe")
    cx, cy = float(x.mean()+980), float(y.mean()+130)
    v, u = np.ogrid[:1080, :1920]
    distance = np.hypot(u-cx, v-cy)
    core = distance < 6.
    rim = (distance > 17.) & (distance < 25.)

    def contrast(image):
        return float(image[core].mean() - image[rim].mean())

    before, after = contrast(reference), contrast(covered)
    # The clear control has a lower elevation and a narrower field of view.
    # Test the disk area as well as the peak to exclude single-pixel glints.
    control = clear[440:545, 670:820]
    direct = float(control.max())
    lit = int(np.count_nonzero(control > 240.))
    if before < 15. or abs(after) >= .35*before or lit < 100:
        raise ValueError(f"Unexpected solar response: {before}, {after}, {direct}")
    return dict(center=[cx, cy], referenceContrast=before, coveredContrast=after,
                clearPeak=direct, clearBrightPixels=lit)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("reference", "covered", "clear"):
        parser.add_argument(key, type=Path)
    arguments = parser.parse_args()
    print(json.dumps(inspect(luma(arguments.reference), luma(arguments.covered),
                             luma(arguments.clear)), indent=2))
