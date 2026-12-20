"""Measure matched camera cycles in world directions, with symmetric resampling of both paths."""

import argparse
import hashlib
import json
import math
from pathlib import Path

import cv2
import numpy as np

from ..retarget_animation import qmatrix


def check(condition, message):
    if not condition:
        raise ValueError(message)


def load(path):
    return json.loads(path.read_bytes())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def ray_basis(rotation, lens, size):
    check(np.shape(rotation) == (3,) and np.isfinite(rotation).all()
          and np.shape(size) == (2,) and min(size) > 0 and np.isfinite(size).all()
          and 0 < lens["verticalFovRadians"] < math.pi
          and np.shape(lens["offsetNdc"]) == (2,) and np.isfinite(lens["offsetNdc"]).all()
          and lens.get("projection", "perspective") == "perspective", "Invalid camera basis")
    angles = np.deg2rad(rotation) * (-.5, .5, -.5)
    world = np.eye(3)
    for axis, angle in enumerate(angles):
        world = world @ qmatrix([*(np.eye(3)[axis] * np.sin(angle)), np.cos(angle)])
    w, h = size
    focal = .5 * h / math.tan(lens["verticalFovRadians"] * .5)
    center = .5 * np.array(size) * (1. + np.array(lens["offsetNdc"])) - .5
    raster = np.array([[1/focal, 0, -center[0]/focal], [0, -1/focal, center[1]/focal], [0, 0, -1.]])
    return world @ raster


def maps(transform, bounds, size):
    x0, y0, x1, y1 = bounds
    check(0 <= x0 < x1 <= size[0] and 0 <= y0 < y1 <= size[1], "Invalid camera measurement area")
    y, x = np.mgrid[y0:y1, x0:x1].astype(np.float32)
    check(np.shape(transform) == (3, 3) and np.isfinite(transform).all(), "Invalid camera transfer")
    transform = np.asarray(transform, np.float64)
    p = cv2.perspectiveTransform(np.dstack((x, y)), transform)
    positive = transform[2, 0] * x + transform[2, 1] * y + transform[2, 2] > 1.e-6
    inside = positive & np.min((p >= 2) & (p < np.array(size) - 3), axis=2)
    return p, inside


def yaw(index):
    # update() first advances after the first presentation snapshot.
    t = min(32, max(0, index - 1))
    return 4. * (1. - math.cos(t * math.pi / 16.))


def summarize(samples):
    check(len(samples) > 0, "Insufficient samples")
    array = np.array(samples)
    check(np.isfinite(array).all(), "Nonfinite samples")
    return dict(pairs=len(samples), mean=float(array.mean()), peak=float(array.max()),
                p95=float(np.percentile(array, 95, method="higher")))


def series(folder, spatial, moving):
    manifest = load(folder / "frames/capture_manifest.json")
    info = load(folder / "runtime.json")
    count = 35 if moving else 17
    images = sorted((folder / "frames").glob("frame_*.png"))
    check([p.name for p in images] == [f"frame_{i:06}.png" for i in range(count)], "Frame identity")
    check(info["fixedSteps"] == count - 1 and info["activeScripts"] == (2 if moving else 1) and
          not info["scriptErrors"] and not info["presentationErrors"], "Trace health")
    check(manifest["capturedFrames"] == count and manifest["fps"] == 60 and
          manifest["width"] == manifest["sceneRenderWidth"] == 2560 and
          manifest["height"] == manifest["sceneRenderHeight"] == 1440, "Native raster contract")
    check(manifest["antiAliasingPipeline"] == (
        "linear-display-spatial-v1" if spatial else "native-hdr-temporal-v4"), "Unexpected pipeline")
    check(not manifest["temporalFallback"] and manifest["temporalHistorySubmission"] ==
          (0 if spatial else count), "Incomplete temporal history")
    log = (folder / "log.txt").read_text(encoding="utf-8", errors="replace")
    check("VUID-" not in log and "Allocator after unload: buffers=0 images=0" in log, "Resource lifetime")
    return manifest, images


def measure(folder, spatial, moving, boxes, rotation):
    manifest, images = series(folder, spatial, moving)
    lens = manifest["cameraLens"]
    size = manifest["width"], manifest["height"]
    rays = ray_basis(rotation, lens, size)
    stats = {key: dict(mae=[], p95=[], gradient=[], tail=[]) for key in boxes}
    first = {}
    prev = {}
    previous = {}
    hashes = hashlib.sha256()
    for i, path in enumerate(images):
        raw = path.read_bytes()
        hashes.update(hashlib.sha256(raw).digest())
        image = cv2.imdecode(np.frombuffer(raw, np.uint8), cv2.IMREAD_GRAYSCALE)
        check(image is not None and image.shape == size[::-1], "Frame resolution")
        now = np.array(rotation) + [0., yaw(i) if moving else 0., 0.]
        transform = np.linalg.solve(ray_basis(now, lens, size), rays)
        for key, box in boxes.items():
            sampling, good = maps(transform, box, size)
            current = cv2.remap(image, sampling, None, cv2.INTER_LINEAR).astype(np.float32)
            if i == 0:
                first[key] = current
            if i >= (2 if moving else 9):
                valid = good & previous[key]
                check(valid.mean() > .4, "Insufficient overlap")
                dif = np.abs(current - prev[key])[valid]
                row = stats[key]
                row["mae"].append(float(dif.mean()))
                row["p95"].append(float(np.percentile(dif, 95)))
                inner = cv2.erode(valid.astype(np.uint8), np.ones((3, 3), np.uint8)).astype(bool)
                check(inner.any(), "Insufficient interior coverage")
                gradient = cv2.magnitude(cv2.Sobel(current, cv2.CV_32F, 1, 0),
                                         cv2.Sobel(current, cv2.CV_32F, 0, 1))
                row["gradient"].append(float(gradient[inner].mean()))
                if moving and i >= 33:
                    row["tail"].append(float(np.abs(current - first[key])[valid].mean()))
            prev[key], previous[key] = current, good
    result = {k: {name: summarize(values) for name, values in row.items() if values} for k, row in stats.items()}
    sources = {name: digest(folder/name) for name in ("runtime.json", "frames/capture_manifest.json", "log.txt")}
    sources["sequence"] = hashes.hexdigest()
    return manifest, dict(metrics=result, sha256=sources, count=len(images))


def compare(first, second, moving, bounds, rotation, *, temporal_control=False):
    boxes = {k: bounds[k] for k in ("wallL", "wallR", "canopy", "glass", "reflect", "floorL", "floorR")}
    a, baseline = measure(first, not temporal_control, moving, boxes, rotation)
    b, candidate = measure(second, False, moving, boxes, rotation)
    for name in ("cameraLens", "qaCameraPosition", "cameraUp", "qaCameraTarget", "viewFogMatch",
                 "sceneTriangles", "skinnedVertices", "bloomSettings", "gradeSettings"):
        check(a[name] == b[name], "Different " + name)
    check(a["qaIsolation"] == b["qaIsolation"] == "beauty" and a["viewFogMatch"] == "matched",
          "Different scene settings")
    return {"moving": moving, "rotation": rotation, "bounds": boxes,
            "control" if temporal_control else "spatial": baseline, "temporal": candidate}


if __name__ == "__main__":
    cv2.setNumThreads(1)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("control", type=Path)
    parser.add_argument("temporal", type=Path)
    parser.add_argument("bounds", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("--pan", action="store_true")
    parser.add_argument("--temporal-control", action="store_true")
    args = parser.parse_args()
    camera, = [node for node in load(args.source)["nodes"] if node["id"] == "camera"]
    angles = camera["components"]["azure.transform"]["data"]["rotation"]
    print(json.dumps(compare(args.control, args.temporal, args.pan, load(args.bounds), angles,
                             temporal_control=args.temporal_control),
                     indent=2, allow_nan=False))
