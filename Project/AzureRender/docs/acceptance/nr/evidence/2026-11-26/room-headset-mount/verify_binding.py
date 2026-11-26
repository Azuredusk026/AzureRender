"""Verify original joint identities, bind-space geometry, normal gameplay and frozen A/B captures."""
import argparse
import hashlib
import json
from pathlib import Path

import numpy as np

from measure_headset import image, masks, mesh
from playable_pose import contrast, parse_glb, trs_matrix
from validation_asset import skeleton as asset_skeleton


def fingerprint(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def skeleton(source, result, geometry, local):
    old, original_bytes = parse_glb(source)
    new, payload = parse_glb(result)
    original_signature, _ = asset_skeleton(old, original_bytes)
    if asset_skeleton(new, payload)[0] != original_signature:
        raise ValueError("Registered asset skeleton identity differs")
    joint, = [i for i, n in enumerate(old["nodes"]) if n.get("name") == "Character_Head"]
    if not (len(new["nodes"]) == len(old["nodes"]) and new["skins"] == old["skins"]
            and new["animations"] == old["animations"] and new["scenes"] == old["scenes"]):
        raise ValueError("Character hierarchy, skin or clips differ")
    for i, (a, b) in enumerate(zip(old["nodes"], new["nodes"])):
        comparable = {k:v for k,v in b.items() if i != joint or k not in ("mesh", "skin")}
        if comparable != a:
            raise ValueError(f"Original character node differs: {i}")
    used = old["buffers"][0]["byteLength"]
    if payload[:used] != original_bytes[:used]:
        raise ValueError("Original animation, morph or geometry bytes differ")
    for table in ("accessors", "bufferViews", "meshes", "materials", "images", "textures"):
        existing = old.get(table, [])
        if existing != new.get(table, [])[:len(existing)]:
            raise ValueError(f"Original {table} entries differ")
    primitive, = new["meshes"][new["nodes"][joint]["mesh"]]["primitives"]

    def attr(i, width, dtype):
        acc = new["accessors"][i]
        view = new["bufferViews"][acc["bufferView"]]
        if view["buffer"] != 0:
            raise ValueError("Expected an embedded bind-space accessor")
        size = np.dtype(dtype).itemsize
        return np.ndarray((acc["count"], width), dtype=dtype, buffer=payload,
                          offset=view.get("byteOffset", 0)+acc.get("byteOffset", 0),
                          strides=(view.get("byteStride", width*size), size))

    skin = old["skins"][0]
    palette = skin["joints"].index(joint)
    attrs = primitive["attributes"]
    joints = attr(attrs["JOINTS_0"], 4, "<u2")
    weights = attr(attrs["WEIGHTS_0"], 4, "<f4")
    if not ((joints[:,0] == palette).all() and (weights == [1,0,0,0]).all()):
        raise ValueError("Accessory is not rigidly bound to its original joint")
    inverse_bind = attr(skin["inverseBindMatrices"], 16, "<f4")[palette].reshape(4,4).T
    points, triangles = mesh(geometry)
    bound = attr(attrs["POSITION"], 3, "<f4")
    local_matrix = trs_matrix([local["translation"], local["rotation"], local["scale"]])
    actual = bound @ inverse_bind[:3,:3].T + inverse_bind[:3,3]
    expected = points @ local_matrix[:3,:3].T + local_matrix[:3,3]
    error = float(np.abs(expected-actual).max())
    if error > 1e-6:
        raise ValueError("Restored accessory exceeds one micrometre in joint space")
    return {"assetSkeletonSHA256": original_signature, "originalNodes": len(old["nodes"]), "clips": len(old["animations"]), "originalBytes": used,
            "vertices": len(points), "triangles": len(triangles), "jointPaletteIndex": palette,
            "jointSpaceMaxAbsoluteMetres": error}


def evaluate(root, playing):
    report = {}
    for weather in ("Night", "Cloudy"):
        d = root/weather
        mask = masks(d)["confirmed"]
        reference = image(d/"original.png")
        source = image(d/"mounted.png")
        candidate = image(root/"bound"/weather/"candidate.png")
        residual = np.abs(candidate-source)
        report[weather] = {"confirmed": int(mask.sum()), "mae": float(np.abs(reference-candidate)[mask].mean()),
                           "changedVsRigid": int((residual.max(2)>0).sum()), "maxDifference": int(residual.max())}
    normal = root/"bound/playable"
    local = json.loads((root/"Night/local.json").read_bytes())
    geometry = root/"Night/accessory.glb"
    report["bind"] = skeleton(normal/"input.glb", normal/"face.glb", geometry, local)
    if not np.array_equal(image(normal/"base.png"), image(normal/"rollback.png")):
        raise ValueError("Normal room rollback differs")
    report["playable"] = contrast(normal, json.loads((root/"Night/camera.json").read_bytes()), geometry,
                                  playing["clip"], playing["time"], local)
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    parser.add_argument("receipt", type=Path)
    args = parser.parse_args()
    receipt = json.loads(args.receipt.read_bytes())
    for name, expected in receipt["files"].items():
        if fingerprint(args.archive/name) != expected:
            raise ValueError(f"Archive differs: {name}")
    if evaluate(args.archive, receipt["animation"]) != receipt["measurements"]:
        raise ValueError("Skinning or replay measurements differ")
    print(json.dumps(receipt["measurements"], indent=2))
