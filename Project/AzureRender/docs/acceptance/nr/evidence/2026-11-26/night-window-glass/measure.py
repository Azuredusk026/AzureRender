"""Register window panes, original background depth, and stellar contrast at pixel centers."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image, ImageFilter

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "2026-11-25" / "room-face-lens"))
from register_regions import mesh, node_world, raster


def rgb(path):
    with Image.open(path) as image:
        return np.asarray(image.convert("RGB"), dtype=np.int16)


def local_peaks(image):
    background = Image.fromarray(image.astype(np.uint8)).filter(ImageFilter.MedianFilter(5))
    return (image - np.asarray(background)).mean(axis=2) > 8


def regions(archive, reference):
    f = json.loads((archive / "camera.json").read_bytes())
    width, height = f["width"], f["height"]
    def matrix(key):
        return np.array([[f[key][f"m{i}{j}"] for j in range(4)] for i in range(4)])
    vp = matrix("projection") @ matrix("worldToCamera") @ np.diag([1, 1, -1, 1])
    if not f["reversedZ"]:
        raise ValueError("Expected the frozen reversed-depth frame")
    raw = np.fromfile(archive / "depth.f32", "<f4").reshape(height, width)[::-1]
    depths = []
    for name in ("m_window_glass", "m_window_part_glass"):
        points, faces = mesh(archive / (name + ".glb"))
        depth, _ = raster(points, faces, np.ones(len(points)), vp @ node_world(f, "/" + name), width, height)
        depths.append(depth)
    fixed, sliding = depths
    sky = (raw == 0) & (np.isfinite(fixed) | np.isfinite(sliding))
    y, x = np.ogrid[:height, :width]
    return {"fixedSky": sky & (fixed <= sliding), "slidingSky": sky & (sliding < fixed),
            "background": sky, "nativePeaks": sky & local_peaks(reference),
            "inspection": sky & (365 <= x) & (x < 438) & (95 <= y) & (y < 175)}


def compare(archive, captures):
    ref = rgb(archive / "original.png")
    masks = regions(archive, ref)
    masks["whole"] = np.ones(ref.shape[:2], dtype=bool)
    reference_peaks = local_peaks(ref)
    sky_peaks = reference_peaks & masks["background"]
    near_peak = np.asarray(Image.fromarray(sky_peaks.astype(np.uint8)).filter(ImageFilter.MaxFilter(3))) > 0
    result = {}
    for name, mask in masks.items():
        if not mask.any():
            raise ValueError(f"Empty reference region: {name}")
        result[name] = {"pixels": int(mask.sum()), "originalPeaks": int((reference_peaks & mask).sum()), "states": {}}
    for case in captures:
        image = rgb(archive / (case + ".png"))
        peaks = local_peaks(image)
        for name, mask in masks.items():
            result[name]["states"][case] = {"meanError": float(np.abs(image[mask] - ref[mask]).mean()),
                                            "strongPixels": int((peaks & mask).sum()),
                                            "nearNativeSkyPeaks": int((peaks & mask & near_peak).sum())}
    return result


def controls(archive, captures):
    masks = regions(archive, rgb(archive / "original.png"))
    pairs = (("base", "fixed-glass"), ("base", "sliding-glass"), ("base", "glass"), ("glass", "routed"),
             ("base", "sky-white"), ("glass", "glass-white"), ("routed", "routed-white"),
             ("routed", "transition"), ("transition", "transition-white"), ("empty-base", "empty-white"),
             ("base", "high"), ("high", "star-off"), ("routed", "routed-high"), ("routed-high", "routed-star-off"),
             ("routed-high", "transition-high"), ("routed", "routed-night"), ("routed-night", "routed-night-high"),
             ("routed-night-high", "routed-night-star-off"), ("base", "rollback"))
    changes = {}
    for first, second in pairs:
        if first not in captures or second not in captures:
            continue
        difference = np.abs(rgb(archive / (first + ".png")) - rgb(archive / (second + ".png"))).max(axis=2)
        changes[first + "/" + second] = {k: {"changed": int((m & (difference > 0)).sum()),
                                             "aboveFour": int((m & (difference > 4)).sum())} for k, m in masks.items()}
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    archive = parser.parse_args().archive
    expected = json.loads(Path(__file__).with_name("results.json").read_bytes())
    for key, fingerprint in expected["files"].items():
        if hashlib.sha256((archive / key).read_bytes()).hexdigest() != fingerprint:
            raise ValueError(f"Archived input differs: {key}")
    if compare(archive, expected["captures"]) != expected["regions"]:
        raise ValueError("Window registration or RGB comparison differs")
    if controls(archive, expected["captures"]) != expected["controls"]:
        raise ValueError("Window visibility or illumination controls differ")
    print("Verified window projection, depth, contrast and RGB scores.")
