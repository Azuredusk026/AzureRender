"""Measure fixed-seed material, window occlusion, and rollback from paired RGB frames."""
import argparse
import json
from pathlib import Path

import numpy as np
from PIL import Image


def rgb(path, size=None):
    with Image.open(path) as image:
        image = image.convert("RGB")
        if size:
            image = image.resize(size, Image.Resampling.LANCZOS)
        return np.asarray(image, dtype=np.int16)


def measure(directory, source, neighbor):
    images = {key: rgb(directory / (key + ".png")) for key in
              ("off", "base", "albedo", "no-frame", "no-frame-off", "rollback")}
    if not np.array_equal(images["base"], images["rollback"]):
        raise ValueError("Material rollback changed the Player frame")
    height, width, _ = images["base"].shape
    if (width, height) != (1280, 720):
        raise ValueError("Reference regions require the registered 1280 by 720 camera")
    original = rgb(source, (width, height))
    adjacent = rgb(neighbor, (width, height))
    yy, xx = np.mgrid[:height, :width]
    sash = (xx >= 698) & (xx <= 715) & (yy < 250) & (np.abs(original - adjacent).max(2) <= 3)
    aperture = (xx >= 668) & (xx < 980) & (yy < 145) | (xx >= 668) & (xx < 750) & (yy >= 145) & (yy < 266)
    def delta(a, b):
        return np.abs(images[a] - images[b]).max(2)
    changed = delta("albedo", "base")
    baseline = delta("base", "off")
    corrected = delta("albedo", "off")
    unobscured = delta("no-frame", "no-frame-off")
    result = {"rollbackDifferentPixels": 0, "regions": {}}
    for k, region in (("frame", np.ones_like(sash)), ("rightWindow", aperture), ("sash", sash)):
        common = region & (baseline > 4) & (corrected > 4)
        colors = {p: images[p][common].mean(0).tolist() for p in ("base", "albedo")} if common.any() else {}
        result["regions"][k] = {
            "pixels": int(region.sum()), "baselineParticlePixels": int((region & (baseline > 4)).sum()),
            "correctedParticlePixels": int((region & (corrected > 4)).sum()),
            "particlePixelsWithoutWindowGeometry": int((region & (unobscured > 4)).sum()),
            "changedMaterialPixels": int((region & (changed > 4)).sum()),
            "commonParticlePixels": int(common.sum()), "commonMeanRGB": colors,
            "correctedToggleMax": int(corrected[region].max())}
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("directory", "source", "neighbor"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    print(json.dumps(measure(args.directory, args.source, args.neighbor), indent=2))
