"""Measure the authored eye track against matching close-ups and pose traces."""

import argparse
import hashlib
import json
from pathlib import Path

import cv2
import numpy as np

from .atrium_lighting_profile import digest, read, require
from .atrium_sign_probe import _json


EYES = {42: "eyeRtJoint", 61: "eyeLfJoint"}
PROTECTED = (296, 295, 285, 282, 279, 278, 277, 274, 271, 270, 88, 104, 118)


def angle(a, b):
    """Shortest arc in degrees, including equivalent opposite quaternion signs."""
    a, b = np.asarray(a, float), np.asarray(b, float)
    require(a.shape == b.shape and a.ndim == 2 and a.shape[1] == 4
            and np.isfinite(a).all() and np.isfinite(b).all(), "Invalid pose rotation")
    lengths = np.linalg.norm(a, axis=1)*np.linalg.norm(b, axis=1)
    require(lengths.min() > 1e-8, "Missing quaternion")
    cosine = np.abs(np.sum(a*b, axis=1))/lengths
    return np.degrees(2*np.arccos(np.minimum(1., cosine)))


def pose_check(candidate, control, clip, frames=780):
    rotations = {key: [] for key in EYES}
    neutral = {key: [] for key in EYES}
    phase = []
    for number, (left, right) in enumerate(zip(candidate, control, strict=True)):
        require(left["frame"] == right["frame"] == number, "Out-of-order pose")
        current, prior = (row["nodes"]["hero"] for row in (left, right))

        def indexed(row):
            joints = {v["index"]: v for v in row["joints"]}
            require(len(joints) == len(row["joints"]), "Duplicate traced joint")
            return joints

        now, old = indexed(current), indexed(prior)
        require(now.keys() == old.keys() and current["morphs"] == prior["morphs"],
                "Joint set or morphs changed")
        for i in PROTECTED:
            require(i in now and now[i] == old[i], "Body, jaw or lip changed")
        for i, name in EYES.items():
            require(now[i]["name"] == old[i]["name"] == name, "Unexpected eye joint")
            rotations[i].append(now[i]["localRotation"])
            neutral[i].append(old[i]["localRotation"])
        layer, = current["animation"]["clipLayers"]
        require(layer["id"] == "focus" and layer["clip"] == clip and abs(layer["weight"]-.45) < 1e-6
                and 0 <= layer["seconds"] < 1.067, "Unexpected expression clock")
        phase.append(layer["seconds"])
    require(len(phase) == frames and max(phase) > 1.06 and min(phase) == 0
            and np.max(np.abs(np.diff(phase))) < .02, "Incomplete or discontinuous expression")
    eyes = {}
    for i, name in EYES.items():
        steps = angle(rotations[i][1:], rotations[i][:-1])
        eyes[name] = dict(maxFromControl=float(angle(rotations[i], neutral[i]).max()),
                          stepP95=float(np.percentile(steps, 95)), stepMax=float(steps.max()),
                          peakAt=int(steps.argmax()+1))
    return dict(frames=frames, equalJoints=list(PROTECTED), equalMorphs=frames,
                clip=clip, clock=[min(phase), max(phase)], degrees=eyes)


def pupils(image):
    """Diagnostic hue centroids only. The estimate is sensitive to iris highlights."""
    require(image.shape == (540, 960, 3) and image.dtype == np.uint8, "Unexpected close-up format")
    hue = cv2.cvtColor(image[160:338, 260:700], cv2.COLOR_BGR2HSV)
    mask = cv2.inRange(hue, (116, 55, 36), (153, 255, 255))
    _, _, stats, centers = cv2.connectedComponentsWithStats(mask, connectivity=8)
    ids = np.argsort(-stats[1:, -1])[:2]+1
    require(len(ids) == 2 and (stats[ids, -1] > 250).all() and np.ptp(centers[ids, 1]) < 30,
            "Both irises must be visible")
    result = []
    for i in ids[np.argsort(centers[ids, 0])]:
        u, v = np.rint(centers[i]).astype(int)
        require(26 <= u <= hue.shape[1]-25 and 24 <= v <= hue.shape[0]-23, "Eye outside close-up")
        h, s, value = hue[v-24:v+23, u-26:u+25].transpose(2, 0, 1)
        y, x = np.where((h >= 7) & (h <= 27) & (s > 96) & (value > 95))
        require(len(x) >= 5, "Insufficient pupil samples")
        result.append([u-26+np.median(x), v-24+np.median(y)])
    return np.asarray(result)


def closeup(root):
    folder = root / "frames"
    manifest = read(folder / "capture_manifest.json")
    keys = ("width", "height", "cameraLens", "cameraUp", "qaCameraPosition", "qaCameraTarget",
            "qaIsolation", "rasterizationSamples", "viewFogMatch")
    view = {k: manifest[k] for k in keys}
    files = sorted(folder.glob("frame_*.png"))
    require(len(files) == 108, "Incomplete 108-frame sequence")
    hashes = hashlib.sha256()
    samples = []
    for index, path in enumerate(files):
        require(path.name == f"frame_{index:06d}.png", "Nonconsecutive captures")
        raw = path.read_bytes()
        hashes.update(hashlib.sha256(raw).digest())
        image = cv2.imdecode(np.frombuffer(raw, np.uint8), cv2.IMREAD_COLOR)
        require(image is not None, "Unreadable close-up")
        samples.append(pupils(image))
    return view, hashes.hexdigest(), np.stack(samples)


def inspect(control, raw, smooth, control_view, raw_view, smooth_view):
    result = {}
    views = [closeup(folder) for folder in (control_view, raw_view, smooth_view)]
    require(views[0][0] == views[1][0] == views[2][0], "Close-up camera mismatch")
    routes = [read(folder / "runtime.json")["routeFrames"] for folder in (control, raw, smooth)]
    require(len(routes[0]) == 780 and routes[0] == routes[1] == routes[2], "Interaction state changed")

    def trace(folder):
        return folder.with_name(folder.name+"-trace") / "pose-frames.jsonl"

    def frames(path):
        with path.open(encoding="utf-8") as stream:
            for row in stream:
                yield json.loads(row)

    for index, (key, folder, clip) in enumerate((("source", raw, 1), ("filtered", smooth, 10)), 1):
        pose = pose_check(frames(trace(folder)), frames(trace(control)), clip)
        displacement = views[index][2] - views[0][2]
        steps = np.linalg.norm(np.diff(displacement, axis=0), axis=2)
        result[key] = dict(pose=pose, estimatePx=dict(stepP95=np.percentile(steps, 95, axis=0).tolist(),
                                                     stepMax=steps.max(0).tolist()))
    return dict(schemaVersion=1, closeup=views[0][0], captures=[v[1] for v in views],
                trace=[digest(trace(p)) for p in (control, raw, smooth)], **result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("poses", type=Path, nargs=3, help="Control, source and filtered player outputs")
    parser.add_argument("captures", type=Path, nargs=3, help="Corresponding 108-frame close-ups")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    proof = inspect(*args.poses, *args.captures)
    with args.output.open("xb") as stream:
        stream.write(_json(proof))
