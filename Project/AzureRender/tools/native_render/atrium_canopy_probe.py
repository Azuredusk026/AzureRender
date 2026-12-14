"""Reconcile animated lift elevations with independently captured 3D bounds."""
import argparse
import hashlib
import json
import struct
from pathlib import Path

import numpy as np

from .atrium_sign_probe import _checked, _json


def anchor_height(times, positions, phase, bounds, target):
    """Translate the complete trajectory by the observed vertical residual."""
    times = np.asarray(times, dtype=float)
    positions = np.asarray(positions, dtype=float)
    boxes = np.asarray([bounds, target], dtype=float)
    if (times.ndim != 1 or len(times) < 2 or positions.shape != (len(times), 3)
            or boxes.shape != (2, 2, 3) or not np.isfinite(boxes).all()
            or not np.isfinite(positions).all() or not np.isfinite(times).all()
            or not times[0] <= phase <= times[-1] or np.any(np.diff(times) <= 0)
            or np.any(boxes[:, 1] <= boxes[:, 0])):
        raise ValueError("Expected finite ordered boxes and a sampled translation curve")
    current = np.array([np.interp(phase, times, v) for v in positions.T])
    residual = boxes[1] - boxes[0] - current
    dy = float(residual[:, 1].mean())
    result = positions.copy()
    result[:, 1] += dy
    return result.astype("<f4"), dy


def adjust_track(raw, phase, matches):
    """Patch only the vertical translation keys of matched, visible slots."""
    length, size = struct.unpack_from("<II", raw, 8)
    if (raw[:8] != b"glTF\x02\0\0\0" or length != len(raw) or raw[16:20] != b"JSON"
            or raw[24 + size:28 + size] != b"BIN\0"):
        raise ValueError("Expected a binary glTF animation")
    doc = json.loads(raw[20:20 + size])
    animation, = doc["animations"]
    output = bytearray(raw)

    def values(index, kind):
        a = doc["accessors"][index]
        view = doc["bufferViews"][a["bufferView"]]
        width = {"SCALAR": 1, "VEC3": 3}[kind]
        if (a["componentType"] != 5126 or a["type"] != kind or view["buffer"] != 0
                or view.get("byteStride", 4 * width) != 4 * width or "sparse" in a
                or a.get("byteOffset", 0) + a["count"] * width * 4 > view["byteLength"]):
            raise ValueError("Unexpected animation or position accessor")
        offset = 28 + size + view.get("byteOffset", 0) + a.get("byteOffset", 0)
        return np.frombuffer(output, "<f4", a["count"] * width, offset).reshape(-1, width)

    def mesh_bounds(index):
        primitive, = doc["meshes"][index]["primitives"]
        p = values(primitive["attributes"]["POSITION"], "VEC3")
        return np.array([p.min(0), p.max(0)], dtype=float)

    changes = []
    used = set()
    observed = set()
    for match in matches:
        node = match["node"]
        mesh = match["observedMesh"]
        if (not 0 <= mesh < len(doc["meshes"]) or mesh in observed
                or not 0 <= node < len(doc["nodes"])):
            raise ValueError("Expected a unique observed mesh and a valid node")
        observed.add(mesh)
        channel, = [c for c in animation["channels"]
                    if c["target"] == {"node": node, "path": "translation"}]
        visibility, = [c for c in animation["extensions"]["AZURE_node_opacity"]["channels"]
                       if c["node"] == node]
        sampler = animation["samplers"][channel["sampler"]]
        opacity = animation["samplers"][visibility["sampler"]]
        if (sampler["interpolation"] != "LINEAR" or opacity["input"] != sampler["input"]
                or sampler["output"] in used):
            raise ValueError("Expected a distinct linear track per slot")
        used.add(sampler["output"])
        times = values(sampler["input"], "SCALAR").ravel()
        alpha = values(opacity["output"], "SCALAR").ravel()
        if not np.isfinite(alpha).all() or np.interp(phase, times, alpha) <= .5:
            raise ValueError("Observation assigned to an invisible slot")
        source = mesh_bounds(doc["nodes"][node]["mesh"])
        target = mesh_bounds(mesh)
        if (np.shape(match["bounds"]) != target.shape
                or not np.allclose(target, match["bounds"], atol=.0001, rtol=0)):
            raise ValueError("Observed bounds disagree with the captured mesh")
        positions = values(sampler["output"], "VEC3")
        corrected, dy = anchor_height(times, positions, phase, source, target)
        original = positions.copy()
        positions[:, 1] = corrected[:, 1]
        error = float(np.abs(np.diff(positions[:, 1] - original[:, 1])).max())
        changes.append(dict(node=node, dy=dy, keys=len(times), maxStepDifference=error))
    return bytes(output), changes


def assemble(baseline, recipe):
    manifest = _checked((baseline / "staged.json").read_bytes(), recipe["manifest"])
    staged = json.loads(manifest)
    files = {}
    for track in recipe["tracks"]:
        name = track["name"]
        if not name or any(c not in "abcdefghijklmnopqrstuvwxyz0123456789_" for c in name):
            raise ValueError("Invalid track identifier")
        key = f"project/dynamic-logistics/{name}.glb"
        if key in files or track["source"] != staged[key] or not track["matches"]:
            raise ValueError("Expected a unique track and the recorded source digest")
        raw = _checked((baseline / key).read_bytes(), staged[key])
        data, _ = adjust_track(raw, track["phase"], track["matches"])
        files[key] = _checked(data, track["output"])
        staged[key] = hashlib.sha256(data).hexdigest()
    files["staged.json"] = _checked(_json(staged), recipe["finalManifest"])
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "receipt", "destination"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    recipe = json.loads(args.receipt.read_bytes())["recipe"]
    files = assemble(args.baseline, recipe)
    args.destination.mkdir()
    for key, data in files.items():
        path = args.destination / key
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as stream:
            stream.write(data)


if __name__ == "__main__":
    main()
