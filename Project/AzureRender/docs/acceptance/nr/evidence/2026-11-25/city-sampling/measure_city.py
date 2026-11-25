"""Register the static skyline and score room-window captures at their native dimensions."""
import argparse
import hashlib
import json
import math
from pathlib import Path
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "room-face-lens"))
from register_regions import mesh, raster


def rgb(path, size=None):
    with Image.open(path) as im:
        im = im.convert("RGB")
        if size and im.size != size:
            im = im.resize(size, Image.Resampling.LANCZOS)
        return np.asarray(im, dtype=np.int16)


def world_transform(level):
    nodes = {n["id"]: n for n in level["nodes"]}
    node = nodes["window-city-8472"]
    world = np.eye(4)
    while node:
        transform = node["components"]["azure.transform"]["data"]
        pitch, yaw, roll = transform["rotation"]
        if pitch or roll:
            raise ValueError("Unexpected city transform")
        cosine, sine = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
        rotation = np.array([[cosine, 0, sine], [0, 1, 0], [-sine, 0, cosine]])
        local = np.eye(4)
        local[:3, :3] = rotation @ np.diag(transform["scale"])
        local[:3, 3] = transform["translation"]
        world = local @ world
        node = nodes.get(node.get("parentId"))
    return world


def register(level, model, camera, size, references):
    def matrix(key):
        return np.array([[camera[key][f"m{i}{j}"] for j in range(4)] for i in range(4)])
    points, triangles = mesh(model)
    view = matrix("projection") @ matrix("worldToCamera") @ np.diag([1, 1, -1, 1])
    width, height = size
    depth, _ = raster(points, triangles, np.ones(len(points)), view @ world_transform(level), width, height)
    y, x = np.mgrid[:height, :width]
    x, y = x * 1280 / width, y * 720 / height
    aperture = ((x >= 360) & (x < 595) & (y >= 160) & (y < 282)
                | (x >= 275) & (x < 328) & (y >= 190) & (y < 282))
    aperture &= ~((x >= 447) & (x <= 541) & (y >= 220))
    reference, night, wheel = references
    first = np.abs(reference - night).max(2) > 8
    second = np.abs(reference - wheel).max(2) > 8
    stable_controls = np.abs(night - wheel).max(2) <= 6
    return aperture & np.isfinite(depth) & first & second & stable_controls


def score(directory, reference, registration, phases):
    base = rgb(directory / "base.png")
    off = rgb(directory / "off.png")
    emission_off = rgb(directory / "no-emission.png")
    if not np.array_equal(base, rgb(directory / "rollback.png")):
        raise ValueError("The restored scene differs from the registered baseline")
    visible = registration & (np.abs(base - off).max(2) > 4)
    emissive = np.abs(base - emission_off).max(2) > 4
    red, green, blue = reference.transpose(2, 0, 1)
    warm = (red > 1.2 * blue) & (green > 1.2 * blue) & (green > 110)
    masks = {"geometryAndToggle": visible, "activeEmission": visible & emissive,
             "warmSourceWindows": visible & warm, "projectedWalls": visible & ~emissive}
    result = {key: {"pixels": int(m.sum()), "originalRGB": reference[m].mean(0).tolist(),
                    "error": {}, "meanRGB": {}} for key, m in masks.items()}
    for phase in phases:
        image = rgb(directory / (phase + ".png"))
        for key, mask in masks.items():
            if not mask.any():
                raise ValueError(f"No confirmed pixels in {key}")
            result[key]["error"][phase] = float(np.abs(image[mask] - reference[mask]).mean())
            result[key]["meanRGB"][phase] = image[mask].mean(0).tolist()
    return result


def fog_comparison(reference, geometry, original, original_off, cropped, cropped_off):
    visible = (geometry & (np.abs(original - original_off).max(2) > 4)
               & (np.abs(cropped - cropped_off).max(2) > 4))
    if not visible.any():
        raise ValueError("No visible city geometry common to both views")
    return {"pixels": int(visible.sum()),
            "before": float(np.abs(original[visible] - reference[visible]).mean()),
            "after": float(np.abs(cropped[visible] - reference[visible]).mean()),
            "changedPixels": int(np.any(original[visible] != cropped[visible], axis=1).sum())}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    receipt = json.loads(Path(__file__).with_name("results.json").read_bytes())
    def check_file(path, expected):
        if hashlib.sha256(path.read_bytes()).hexdigest() != expected:
            raise ValueError(f"File differs from the receipt: {path}")
    camera = json.loads((args.archive / "registration-camera.json").read_bytes())
    level = json.loads((args.archive / "registration-level.json").read_bytes())
    model = args.archive / "registered-city.glb"
    check_file(model, receipt["source"]["modelSHA256"])
    for label, fingerprint in receipt["controls"].items():
        check_file(args.archive / (label + ".png"), fingerprint)
    for name, record in receipt["resolutions"].items():
        folder = args.archive / name
        size = (record["width"], record["height"])
        for phase, capture in record["captures"].items():
            check_file(folder / (phase + ".png"), capture["frame"])
        refs = [rgb(args.archive / (label + ".png"), size) for label in ("20-City", "13-Night", "25-FerrisWheel")]
        region = register(level, model, camera, size, refs)
        phases = [k for k in record["captures"] if k not in ("off", "rollback")]
        if int(region.sum()) != record["sourceGeometryPixels"] or score(folder, refs[0], region, phases) != record["regions"]:
            raise ValueError(f"Registration or scores differ for {name}")
        print(f"{name}: {len(record['captures'])} frames, {record['regions']['geometryAndToggle']['pixels']} city pixels")
        if name == "2078-matched":
            original = args.archive / "2078"
            comparison = fog_comparison(refs[0], region, rgb(original / "base.png"), rgb(original / "off.png"),
                                        rgb(folder / "base.png"), rgb(folder / "off.png"))
            if comparison != receipt["samePixelsFog"]:
                raise ValueError("Cross-view comparison differs")
