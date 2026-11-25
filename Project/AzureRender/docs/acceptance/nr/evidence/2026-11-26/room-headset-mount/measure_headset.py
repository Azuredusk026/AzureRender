"""Check an original-depth registered rigid accessory against whole-room captures."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "2026-11-25/room-face-lens"))
from register_regions import mesh, node_world, raster


def image(path):
    with Image.open(path) as source:
        return np.asarray(source.convert("RGB"), dtype=np.int16)


def masks(root):
    frame = json.loads((root / "camera.json").read_bytes())
    def matrix(name):
        return np.array([[frame[name][f"m{i}{j}"] for j in range(4)] for i in range(4)])
    points, triangles = mesh(root / "accessory.glb")
    transform = matrix("projection") @ matrix("worldToCamera") @ np.diag([1, 1, -1, 1])
    transform = transform @ node_world(frame, "/m_Headphone_cat")
    width, height = frame["width"], frame["height"]
    depths, _ = raster(points, triangles, np.ones(len(points), np.uint8), transform, width, height)
    raw = np.fromfile(root / "depth.f32", "<f4").reshape(height, width)[::-1]
    near, far = frame["near"], frame["far"]
    native = near*far / (near + raw*(far-near))
    silhouette = np.isfinite(depths)
    visible = silhouette & (np.abs(depths-native) < .002)
    occluded = silhouette & (native < depths-.002)
    rectangles = {"Night": ((418,66,432,80),(614,0,634,21)), "Cloudy": ((380,102,395,114),(573,13,588,27))}
    ears = {}
    y, x = np.ogrid[:height, :width]
    for name, (x0, y0, x1, y1) in zip(("leftEar", "rightEar"), rectangles[root.name]):
        ears[name] = visible & (x >= x0) & (x < x1) & (y >= y0) & (y < y1)
    return {**ears, "confirmed": visible, "closerSurface": occluded, "projected": silhouette, "outsideProjection": ~silhouette,
            "whole": np.ones_like(visible)}


def evaluate(root):
    original = image(root / "original.png")
    base = image(root / "base.png")
    if not np.array_equal(base, image(root / "rollback.png")):
        raise ValueError("Whole-frame rollback differs")
    regions = masks(root)
    results = {key: {"pixels": int(area.sum()), "cases": {}} for key, area in regions.items()}
    for name in ("leftEar", "rightEar"):
        results[name]["originalMedianRGB"] = np.median(original[regions[name]], axis=0).tolist()
    for case in ("base", "mounted", "emission-off", "rough"):
        pixels = image(root / (case+".png"))
        delta = np.abs(pixels-base).max(axis=2)
        error = np.abs(pixels-original).mean(axis=2)
        for key, area in regions.items():
            results[key]["cases"][case] = {"changed": int(((delta > 0) & area).sum()),
                "changedAbove4": int(((delta > 4) & area).sum()),
                "mae": float(error[area].mean()) if area.any() else None}
            if key in ("leftEar", "rightEar"):
                results[key]["cases"][case]["medianRGB"] = np.median(pixels[area], axis=0).tolist()
    return results


def verify(root, receipt):
    for name, expected in receipt["files"].items():
        if hashlib.sha256((root/name).read_bytes()).hexdigest() != expected:
            raise ValueError(f"File differs: {name}")
    for weather in ("Night", "Cloudy"):
        rows = evaluate(root/weather)
        if rows != receipt["weather"][weather]["regions"]:
            raise ValueError(f"Registered pixels or errors differ: {weather}")
        print(weather, rows["confirmed"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("receipt", type=Path)
    args = parser.parse_args()
    verify(args.archive, json.loads(args.receipt.read_bytes()))
