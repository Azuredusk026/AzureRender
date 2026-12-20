"""Measure indirect lighting on the geometry of the supplied actor's initial pose."""

import argparse
import copy
import math
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

from ..retarget_animation import read_glb, world_matrices
from .atrium_lighting_profile import digest, read, require, world_transform
from .atrium_planar_audit import unit
from .atrium_sign_probe import _json


def check_pair(on, off):
    reduced = copy.deepcopy(on)
    components = [node["components"] for node in reduced["nodes"]]
    grids = [c["azure.indirect-light-grid"]["data"] for c in components if "azure.indirect-light-grid" in c]
    require(len(grids) == 1 and grids[0]["enabled"], "Expected one indirect light grid")
    paths = []
    kept = []
    for item in reduced["nodes"]:
        c = item["components"]
        kinds = {"azure.indirect-light-grid", "azure.diffuse-reflector"}.intersection(c)
        if not kinds:
            kept.append(item)
            continue
        require(len(kinds) == 1 and not item["resourceId"] and not item["parentId"]
                and not c["azure.renderable"]["data"]["visible"]
                and set(c) == kinds | {"azure.transform", "azure.renderable"}, "Visible or scripted receiver")
        if "azure.diffuse-reflector" in c:
            require(c["azure.diffuse-reflector"]["data"]["enabled"], "Inactive receiver")
            paths.append(item["id"])
    reduced["nodes"] = kept
    hero, = [n for n in kept if n["id"] == "hero"]
    blocker = hero["components"].pop("azure.indirect-light-blocker")["data"]
    require(blocker["enabled"] and 0 < blocker["opacity"] <= 1 and len(set(paths)) == len(paths) > 0,
            "Invalid blocker or receivers")
    require(reduced == off, "Non-lighting inputs changed")
    return hero, dict(grid=grids[0], blocker=blocker, receivers=len(paths))


def values(doc, binary, index):
    spec = doc["accessors"][index]
    view = doc["bufferViews"][spec["bufferView"]]
    require("sparse" not in spec and view["buffer"] == 0 and not spec.get("normalized"),
            "Unsupported accessor encoding")
    dtype = np.dtype({5126: "<f4", 5123: "<u2", 5121: "u1"}[spec["componentType"]])
    width = {"VEC3": 3, "VEC4": 4, "SCALAR": 1, "MAT4": 16}[spec["type"]]
    n, stride = spec["count"], view.get("byteStride", width*dtype.itemsize)
    offset = spec.get("byteOffset", 0)
    require(n > 0 and 0 <= offset and stride >= width*dtype.itemsize
            and offset+(n-1)*stride+width*dtype.itemsize <= view["byteLength"], "Invalid accessor range")
    return np.ndarray((n, width), dtype, binary, view.get("byteOffset", 0)+offset,
                      (stride, dtype.itemsize))


def initial_skin(doc, binary, clip):
    """Reconstruct just the authored pose at time zero. Runtime IK and springs are excluded."""
    skin, = doc["skins"]
    nodes = doc["nodes"]
    parents = [-1]*len(nodes)
    trs = []
    for i, entry in enumerate(nodes):
        require("matrix" not in entry, "Expected local joint TRS")
        for child in entry.get("children", []):
            require(0 <= child < len(nodes) and parents[child] < 0, "Ambiguous joint parent")
            parents[child] = i
        trs.append([entry.get("translation", [0]*3), entry.get("rotation", [0, 0, 0, 1]),
                    entry.get("scale", [1]*3)])
    anim = doc["animations"][clip]
    seen = set()
    for channel in anim["channels"]:
        sampler = anim["samplers"][channel["sampler"]]
        target = channel["target"]
        key = target["node"], {"translation": 0, "rotation": 1, "scale": 2}[target["path"]]
        require(key not in seen and sampler.get("interpolation", "LINEAR") in ("LINEAR", "STEP")
                and values(doc, binary, sampler["input"])[0, 0] == 0, "Missing start pose")
        seen.add(key)
        trs[key[0]][key[1]] = values(doc, binary, sampler["output"])[0]
    inverse = values(doc, binary, skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
    require(len(inverse) == len(skin["joints"]), "Inverse bind count changed")
    world = np.stack(world_matrices(trs, parents))
    return world[skin["joints"]] @ inverse


def project(world, view):
    lens = view["cameraLens"]
    require(lens["offsetNdc"] == [0, 0] and lens["projection"] == "perspective"
            and 0 < lens["verticalFovRadians"] < math.pi, "Unsupported projection")
    eye = np.asarray(view["qaCameraPosition"], float)
    forward = unit(np.asarray(view["qaCameraTarget"], float) - eye)
    right = unit(np.cross(forward, view["cameraUp"]))
    up = np.cross(right, forward)
    basis = np.stack((right, -up, forward))
    pixels = (world-eye) @ basis.T
    require((pixels[:, 2] >= lens["nearPlane"]).all(), "Actor crosses near plane")
    focal = view["height"]/(2*math.tan(.5*lens["verticalFovRadians"]))
    return pixels[:, :2] * focal / pixels[:, 2:3] + np.array([view["width"], view["height"]])*.5


def project_geometry(asset_path, transform, view):
    doc, chunks = read_glb(asset_path)
    binary = chunks[1][1]
    skin = initial_skin(doc, binary, 9)
    mask = np.zeros((view["height"], view["width"]), np.uint8)
    count = 0
    indexed = set()
    for item in doc["nodes"]:
        if "mesh" not in item:
            continue
        require(item["skin"] == 0, "Unexpected skin")
        for prim in doc["meshes"][item["mesh"]]["primitives"]:
            attrs = prim["attributes"]
            key = tuple(attrs[n] for n in ("POSITION", "JOINTS_0", "WEIGHTS_0"))+(prim["indices"],)
            if key in indexed:
                continue
            indexed.add(key)
            xyz, joints, weights, ids = (values(doc, binary, k) for k in key)
            require(prim.get("mode", 4) == 4 and np.max(ids) < len(xyz) and np.max(joints) < len(skin)
                    and np.min(weights) >= 0 and len(xyz) == len(joints) == len(weights)
                    and np.allclose(weights.sum(1), 1., atol=1.e-4), "Invalid skin weights or indices")
            blend = np.einsum("ij,ijkm->ikm", weights, skin[joints])
            pos = np.einsum("ijk,ik->ij", blend, np.column_stack((xyz, np.ones(len(xyz)))))
            xy = project((pos @ transform.T)[:, :3], view)
            triangles = np.rint(16*(xy-.5)).astype(np.int32)[ids.reshape(-1, 3)]
            for triangle in triangles:
                cv2.fillConvexPoly(mask, triangle, 1, shift=4)
            count += len(triangles)
    require(count and mask.any(), "No projected skin")
    return mask, dict(joints=len(skin), triangles=count, clip=doc["animations"][9]["name"])


def measure(current, control, footprint):
    require(current.dtype == control.dtype == np.uint8 and current.shape == control.shape
            and current.shape == (*footprint.shape, 3), "Incompatible comparison")
    kernel = np.ones((9, 9), np.uint8)
    interior = cv2.erode(footprint, kernel) != 0
    exterior = cv2.dilate(footprint, kernel) == 0
    delta = current.astype(np.int16) - control
    stats = {}
    for label, region in (("inside", interior), ("outside", exterior)):
        a = delta[region]
        require(len(a) > 0, "Empty measurement region")
        change = np.abs(a).max(axis=1)
        stats[label] = dict(pixels=len(a), changed=int((change > 0).sum()), above3=int((change > 3).sum()),
                            rgbMean=a.mean(0).tolist(), absoluteMean=float(np.abs(a).mean()),
                            p95=float(np.percentile(change, 95)), positive=int((a > 0).sum()),
                            negative=int((a < 0).sum()))
    return dict(samples=stats, marginPixels=4, changed=int(np.count_nonzero(delta.any(2))),
                clipGrowth=int((current == 255).sum())-int((control == 255).sum()))


def pose_frames(model, current, control):
    """Return a pair of registered beauty views of the first idle pose."""
    frames, images = [], []
    view = None
    for path in (current, control):
        manifest = path / "frames/capture_manifest.json"
        png = path / "frames/frame_000000.png"
        meta = read(manifest)
        state = read(path / "runtime.json")
        node, = [n for n in state["nodes"] if n["id"] == "hero"]
        require(node["visible"] and np.allclose(node["translation"], model[:3, 3], atol=1.e-5),
                "Actor moved away from the authored pose")
        actor, = [n for n in state["animations"] if n["node"] == "hero"]
        sample, = actor["samples"]
        require(sample["clip"] == 9 and sample["time"] == 0 and sample["weight"] == 1
                and not state["scriptErrors"] and not state["presentationErrors"], "Unexpected animation state")
        snap = {k: meta[k] for k in ("width", "height", "cameraLens", "cameraUp", "qaCameraPosition",
                "qaCameraTarget", "viewFogMatch", "skinnedVertices", "qaIsolation", "rasterizationSamples")}
        require((view is None or view == snap) and meta["qaIsolation"] == "beauty"
                and meta["viewFogMatch"] == "disabled" and meta["skinnedVertices"] > 0, "Incompatible capture")
        view = snap
        with Image.open(png) as source:
            images.append(np.asarray(source.convert("RGB")))
        frames.append(dict(image=digest(png), manifest=digest(manifest), runtime=digest(path/"runtime.json")))
    return frames, images, view


def audit(asset, lit, unlit, current, control):
    level = read(lit)
    hero, settings = check_pair(level, read(unlit))
    model = world_transform(level, hero)
    frames, images, view = pose_frames(model, current, control)
    shape, mesh = project_geometry(asset, model, view)
    result = measure(*images, shape)
    return dict(asset=digest(asset), levels=[digest(lit), digest(unlit)], transport=settings, frames=frames,
                camera=view, mesh=mesh, result=result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("asset", "lit", "unlit", "current", "control", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    result = audit(args.asset, args.lit, args.unlit, args.current, args.control)
    with args.output.open("xb") as stream:
        stream.write(_json(result))


if __name__ == "__main__":
    main()
