"""Project the registered wheel and gondola alpha silhouettes into the right window."""
import argparse
from io import BytesIO
import json
from pathlib import Path
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[6] / "tools"))
from convert_material_semantics import read_asset


def rotation_matrix(quaternion):
    x, y, z, w = quaternion
    return np.array([[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                     [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                     [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]])


def sample_rotation(times, values, seconds):
    index = np.clip(np.searchsorted(times, seconds, side="right")-1, 0, len(times)-2)
    fraction = np.clip((seconds-times[index])/(times[index+1]-times[index]), 0, 1)
    first, last = values[index:index+2].astype(float)
    dot = np.dot(first, last)
    if dot < 0:
        last, dot = -last, -dot
    if dot > .9995:
        value = (1-fraction)*first + fraction*last
    else:
        angle = np.arccos(np.clip(dot, -1, 1))
        value = np.sin((1-fraction)*angle)*first + np.sin(fraction*angle)*last
    return value / np.linalg.norm(value)


def project(model, camera, seconds):
    doc, tail = read_asset(model)
    blob = memoryview(tail)[8:]

    def accessor(index):
        item = doc["accessors"][index]
        view = doc["bufferViews"][item["bufferView"]]
        dtype = np.dtype({5126: "<f4", 5125: "<u4", 5123: "<u2", 5121: "u1"}[item["componentType"]])
        width = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}[item["type"]]
        return np.ndarray((item["count"], width), dtype, buffer=blob,
                          offset=view.get("byteOffset", 0)+item.get("byteOffset", 0),
                          strides=(view.get("byteStride", width*dtype.itemsize), dtype.itemsize))

    animation, = doc["animations"]
    for channel in animation["channels"]:
        target = channel["target"]
        sampler = animation["samplers"][channel["sampler"]]
        assert target["path"] == "rotation" and sampler["interpolation"] == "LINEAR"
        doc["nodes"][target["node"]]["rotation"] = sample_rotation(
            accessor(sampler["input"]).ravel(), accessor(sampler["output"]), seconds)

    world = {}
    def visit(index, parent):
        node = doc["nodes"][index]
        local = np.eye(4)
        local[:3, :3] = rotation_matrix(node.get("rotation", [0, 0, 0, 1])) @ np.diag(node.get("scale", [1, 1, 1]))
        local[:3, 3] = node.get("translation", [0, 0, 0])
        world[index] = parent @ local
        for child in node.get("children", []):
            visit(child, world[index])
    for root in doc["scenes"][doc.get("scene", 0)]["nodes"]:
        visit(root, np.eye(4))

    skin, = doc["skins"]
    primitive, = doc["meshes"][0]["primitives"]
    attributes = primitive["attributes"]
    binds = accessor(skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
    palette = np.stack([world[i] for i in skin["joints"]]) @ binds
    points = accessor(attributes["POSITION"])
    bones, weights = (accessor(attributes[key]) for key in ("JOINTS_0", "WEIGHTS_0"))
    positions = np.einsum("nwij,nj,nw->ni", palette[bones], np.c_[points, np.ones(len(points))], weights)
    def matrix(key):
        return np.array([[camera[key][f"m{i}{j}"] for j in range(4)] for i in range(4)])
    clip = positions @ (matrix("projection") @ matrix("worldToCamera") @ np.diag([1, 1, -1, 1])).T
    assert (clip[:, 3] > 0).all()
    screen = (clip[:, :2]/clip[:, 3:] * [1, -1]+1)*[640, 360] - [650, 0]
    mat = doc["materials"][primitive["material"]]
    tex = mat["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    view = doc["bufferViews"][doc["images"][doc["textures"][tex]["source"]]["bufferView"]]
    offset = view.get("byteOffset", 0)
    alpha = np.array(Image.open(BytesIO(blob[offset:offset+view["byteLength"]])).convert("RGBA"))[:, :, 3]
    uv = accessor(attributes["TEXCOORD_0"])
    masks = np.zeros((3, 290, 360), bool)
    names = [doc["nodes"][i]["name"] for i in skin["joints"]]
    primary = bones[np.arange(len(bones)), np.argmax(weights, axis=1)]
    classes = np.array([0 if name == "Wheel" else 1 if name.startswith("Gondola") else 2 for name in names])
    for tri in accessor(primitive["indices"]).reshape(-1, 3):
        vertices = screen[tri]
        x0, y0 = np.maximum(0, np.floor(vertices.min(0)).astype(int))
        x1, y1 = np.minimum([360, 290], np.ceil(vertices.max(0)).astype(int))
        if x0 >= x1 or y0 >= y1:
            continue
        ab, ac = vertices[1:] - vertices[0]
        det = ab[0]*ac[1] - ab[1]*ac[0]
        if abs(det) < 1e-8:
            continue
        yy, xx = np.mgrid[y0:y1, x0:x1]
        dx, dy = xx+.5-vertices[0, 0], yy+.5-vertices[0, 1]
        u, v = (dx*ac[1]-dy*ac[0])/det, (ab[0]*dy-ab[1]*dx)/det
        bary = np.stack((1-u-v, u, v), axis=2)
        iy, ix = np.where((bary >= 0).all(2))
        if not len(iy):
            continue
        perspective = bary[iy, ix]/clip[tri, 3]
        coords = (perspective @ uv[tri])/perspective.sum(1)[:, None]
        height, width = alpha.shape
        hit = alpha[np.floor(coords[:, 1]*height).astype(int) % height,
                    np.floor(coords[:, 0]*width).astype(int) % width] >= 255*mat["alphaCutoff"]
        # Exclude triangles bridging two part classes from part-specific colour measurements.
        layers = classes[primary[tri]]
        if np.all(layers == layers[0]):
            masks[layers[0], iy[hit]+y0, ix[hit]+x0] = True
    return masks


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", type=Path)
    parser.add_argument("camera", type=Path)
    parser.add_argument("seconds", type=float)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    np.savez_compressed(args.output, parts=project(args.model, json.loads(args.camera.read_bytes()), args.seconds))
