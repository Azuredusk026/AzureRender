"""Check an isolated, unit-rate GLB rotation interval independently of the native player."""
from bisect import bisect_right
import math
from pathlib import Path
import struct
import sys

from audit import unit, velocity

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from build_face_sdf import parse_glb


def values(gltf, buffer, index, width):
    accessor = gltf["accessors"][index]
    view = gltf["bufferViews"][accessor["bufferView"]]
    if (accessor["componentType"] != 5126 or "sparse" in accessor or view["buffer"] != 0
            or accessor["type"] != {1: "SCALAR", 4: "VEC4"}[width]):
        raise ValueError("Expected dense float keys from the embedded buffer")
    start = view.get("byteOffset", 0) + accessor.get("byteOffset", 0)
    stride = view.get("byteStride", 4 * width)
    return [struct.unpack_from("<" + "f" * width, buffer, start + i * stride)
            for i in range(accessor["count"])]


def rotation_keys(model, clip, path):
    gltf, buffer = parse_glb(Path(model))
    candidates = list(range(len(gltf["nodes"])))
    for part in path.split("/"):
        node, = [i for i in candidates if gltf["nodes"][i].get("name") == part]
        candidates = gltf["nodes"][node].get("children", [])
    animation = gltf["animations"][clip]
    sampler, = [animation["samplers"][c["sampler"]] for c in animation["channels"]
                if c["target"]["path"] == "rotation" and c["target"]["node"] == node]
    if sampler.get("interpolation", "LINEAR") != "LINEAR":
        raise ValueError("Source confirmation requires glTF linear quaternion keys")
    times = [x for x, in values(gltf, buffer, sampler["input"], 1)]
    keys = [unit(key) for key in values(gltf, buffer, sampler["output"], 4)]
    return times, keys


def interpolate(a, b, weight):
    dot = sum(x*y for x, y in zip(a, b, strict=True))
    b = [-x for x in b] if dot < 0 else b
    angle = math.acos(min(1., abs(dot)))
    if angle < 1e-8:
        return a
    return [(x * math.sin(angle * (1-weight)) + y * math.sin(angle * weight)) / math.sin(angle)
            for x, y in zip(a, b, strict=True)]


def confirm_peak(document, rows, fps, window):
    """Accept only a peak entirely inside one linear key span with both endpoints matched."""
    joint = window["joint"]
    index = window["peakFrame"]
    pair = rows[index - 1:index + 1]
    if any(len(row["samples"]) != 1 or row["samples"][0]["weight"] != 1 for row in pair):
        return None
    a, b = [row["samples"][0] for row in pair]
    if a["clip"] != b["clip"] or not math.isclose(b["seconds"] - a["seconds"], 1/fps, abs_tol=1e-7):
        return None
    times, keys = rotation_keys(document["model"], a["clip"], document["joints"][joint])
    i = bisect_right(times, a["seconds"])
    if i == 0 or i >= len(times) or b["seconds"] > times[i]:
        return None
    start, end = times[i-1:i+1]
    for row, sample in zip(pair, (a, b), strict=True):
        expected = interpolate(keys[i-1], keys[i], (sample["seconds"]-start) / (end-start))
        actual = row["local"][joint]
        if min(math.dist(expected, actual), math.dist(expected, [-x for x in actual])) > 1e-5:
            return None
    speed = math.hypot(*velocity(keys[i-1], keys[i], end-start))
    return dict(clip=a["clip"], joint=joint, keySeconds=[start, end],
                sampleSeconds=[a["seconds"], b["seconds"]], degreesPerSecond=speed)
