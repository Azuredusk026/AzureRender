"""Check mirror controls and geometric support of changes using world-space capsules."""
import argparse
import copy
import math
from pathlib import Path

import numpy as np
from PIL import Image

from .atrium_lighting_profile import digest, read, require
from .atrium_sign_probe import _json


def paired_scene(scene, off):
    """Exclude only the reflection node and per-object source flags from the comparison."""
    test = copy.deepcopy(scene)
    nodes = test["nodes"]
    mirror, = [n for n in nodes if "azure.planar-reflector" in n["components"]]
    components = mirror["components"]
    transform = components["azure.transform"]["data"]
    optical = components["azure.planar-reflector"]["data"]
    require(not mirror.get("parentId") and not mirror.get("resourceId") and
            transform["rotation"] == [90, 0, 0] and transform["scale"] == [1, 1, 1]
            and optical["enabled"] and optical["markedOnly"], "Expected one horizontal selective mirror")
    nodes.remove(mirror)
    ids = [n["id"] for n in nodes]
    require(len(ids) == len(set(ids)), "Duplicate scene node")
    sources = []
    for node in nodes:
        flag = node["components"].pop("azure.planar-source", None)
        if flag is not None:
            require(flag["data"]["enabled"], "Unexpected disabled source")
            sources.append(node["id"])
    require(test == off, "Non-mirror scene inputs changed")
    require(len(sources) == 11 and "hero" in sources
            and all(k.startswith("moving-logistics-") for k in sources if k != "hero"),
            "Expected the character and ten cargo paths")
    hero = nodes[ids.index("hero")]
    require(not hero.get("parentId"), "Expected a world-space character")
    actor = hero["components"]["azure.transform"]["data"]
    require(actor["scale"] == [1, 1, 1] and actor["rotation"] == [0, 0, 0], "Unexpected actor transform")
    shape = hero["components"]["azure.character"]["data"]
    center = np.array(actor["translation"], dtype=float)
    center[1] += shape["centerOffset"]
    return dict(sources=sources, planeY=transform["translation"][1], options=optical,
                center=center.tolist(), radius=shape["radius"], halfHeight=shape["halfHeight"])


def unit(values):
    length = np.linalg.norm(values)
    require(np.isfinite(length) and length > 1.e-8, "Degenerate camera")
    return values / length


def capsule_pixels(view, rig, size, y, x, *, reflected):
    """Test perspective rays against the vertical spine segment and both caps."""
    lens = view["cameraLens"]
    require(lens["projection"] == "perspective" and lens["offsetNdc"] == [0, 0]
            and 0 < lens["verticalFovRadians"] < math.pi, "Expected an unshifted perspective camera")
    eye = np.asarray(view["qaCameraPosition"], float)
    forward = unit(np.asarray(view["qaCameraTarget"], float) - eye)
    right = unit(np.cross(forward, view["cameraUp"]))
    up = np.cross(right, forward)
    width, height = size
    focal = height / (2 * math.tan(lens["verticalFovRadians"] / 2))
    ray = (forward * focal + np.outer(x + .5 - width / 2, right)
           + np.outer(height / 2 - y - .5, up))
    center = np.array(rig["center"], float)
    radius, half = rig["radius"], rig["halfHeight"]
    require(half > 0 and radius > 0 and eye[1] > rig["planeY"], "Invalid capsule or camera side")
    if reflected:
        center[1] = 2 * rig["planeY"] - center[1]
    offset = center - eye
    # Solve the ray/axis closest points first. Clamp to the finite segment,
    # then recompute the nearest nonnegative ray parameter for that endpoint.
    horizontal = ray[:, [0, 2]]
    norm = np.sum(horizontal**2, axis=1)
    parameter = np.divide(horizontal @ offset[[0, 2]], norm, out=np.zeros(len(y)), where=norm > 1.e-16)
    endpoint = np.broadcast_to(offset, ray.shape).copy()
    endpoint[:, 1] += np.clip(ray[:, 1]*parameter - offset[1], -half, half)
    t = np.maximum(0., np.sum(endpoint*ray, axis=1)/np.sum(ray**2, axis=1))
    inside = np.sum((ray*t[:, None] - endpoint)**2, axis=1) <= radius**2
    if reflected:
        inside &= eye[1] + t*ray[:, 1] <= rig["planeY"]
    return inside


def changed_area(view, rig, on, off):
    require(on.shape == off.shape and on.dtype == off.dtype == np.uint8 and on.ndim == 3
            and on.shape[2] == 3, "Expected matching RGB8 images")
    delta = np.abs(on.astype(np.int16) - off).max(axis=2)
    y, x = np.where(delta > 3)
    require(len(y) > 0, "No measurable mirror response")
    size = list(on.shape[1::-1])
    mirror = capsule_pixels(view, rig, size, y, x, reflected=True)
    direct = capsule_pixels(view, rig, size, y, x, reflected=False)
    return dict(resolution=size, changed=int((delta > 0).sum()), above3=len(y), above10=int((delta > 10).sum()),
                centroid=[float(x.mean()), float(y.mean())], reflectedCapsule=int(mirror.sum()),
                directCapsule=int(direct.sum()), clipGrowth=int((on == 255).sum() - (off == 255).sum()),
                maximum=int(delta.max()))


def audit(on_scene, off_scene, on_frames, off_frames):
    rig = paired_scene(read(on_scene), read(off_scene))
    keys = ("cameraLens", "cameraUp", "qaCameraPosition", "qaCameraTarget", "viewFogMatch", "skinnedVertices",
            "qaDisableFaceCulling", "rasterizationSamples", "qaIsolation")
    records, images = [], []
    for directory in (on_frames, off_frames):
        meta = directory / "capture_manifest.json"
        png = directory / "frame_000000.png"
        manifest = read(meta)
        snap = {k: manifest[k] for k in keys}
        require(snap["qaIsolation"] == "beauty" and snap["viewFogMatch"] == "disabled"
                and snap["skinnedVertices"] > 0 and not snap["qaDisableFaceCulling"], "Invalid character view")
        if records:
            require(view == snap, "Capture cameras or raster modes differ")
        view = snap
        with Image.open(png) as frame:
            images.append(np.asarray(frame.convert("RGB")))
        records.append(dict(manifest=digest(meta), image=digest(png)))
    result = changed_area(view, rig, *images)
    require(result["reflectedCapsule"] > result["above3"] / 2 and result["clipGrowth"] <= 0,
            "Expected a visible reflection without new saturation")
    return dict(inputs=[digest(on_scene), digest(off_scene)], frames=records, rig=rig, view=view, result=result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("on_scene", "off_scene", "on_frames", "off_frames", "output"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    detail = audit(args.on_scene, args.off_scene, args.on_frames, args.off_frames)
    with args.output.open("xb") as file:
        file.write(_json(detail))


if __name__ == "__main__":
    main()
