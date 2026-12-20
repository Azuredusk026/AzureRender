"""Compare measured planar reflection changes to the mirrored initial skinned mesh."""

import argparse
from pathlib import Path
import re

import cv2
import numpy as np

from .atrium_bounce_audit import pose_frames, project_geometry
from .atrium_lighting_profile import digest, read, require, world_transform
from .atrium_planar_audit import paired_scene
from .atrium_sign_probe import _json


def mirror_matrix(height):
    require(np.isfinite(height), "Invalid mirror height")
    result = np.diag([1., -1., 1., 1.])
    result[1, 3] = 2*height
    return result


def distribution(on, off, reflected, direct, extent):
    require(on.shape == off.shape and on.dtype == off.dtype == np.uint8
            and on.ndim == 3 and on.shape[2] == 3, "Expected an RGB8 pair")
    height, width = on.shape[:2]
    require(reflected.shape == direct.shape == (height, width)
            and reflected.any() and direct.any(), "Missing projected actor")
    w, h = extent
    require(0 < w <= width and 0 < h <= height, "Invalid planar target")
    delta = np.abs(on.astype(np.int16) - off).max(axis=2)
    # Distances use display pixels. The narrow dilation is one target pixel
    # to account for the mirror's reduced resolution and bilinear sampling.
    pitch = max(width/w, height/h)
    distance = cv2.distanceTransform((reflected == 0).astype(np.uint8), cv2.DIST_L2, cv2.DIST_MASK_PRECISE)
    groups = {}
    for threshold in (3, 10):
        valid = delta > threshold
        values = distance[valid]
        require(len(values) > 0, "No measurable high-contrast change")
        groups[str(threshold)] = dict(pixels=len(values), onMesh=int((values == 0).sum()),
                                      oneTexel=int((values <= pitch).sum()),
                                      direct=int(np.count_nonzero(direct[valid])),
                                      p50=float(np.median(values)), p90=float(np.percentile(values, 90)))
    return dict(pitch=pitch, reflectedPixels=int(np.count_nonzero(reflected)),
                directPixels=int(np.count_nonzero(direct)), thresholds=groups)


def audit(asset, lit, unlit, current, control):
    scene = read(lit)
    rig = paired_scene(scene, read(unlit))
    hero, = [node for node in scene["nodes"] if node["id"] == "hero"]
    model = world_transform(scene, hero)
    frames, images, view = pose_frames(model, current, control)
    direct, mesh = project_geometry(asset, model, view)
    reflected, other = project_geometry(asset, mirror_matrix(rig["planeY"]) @ model, view)
    require(mesh == other, "Reflected geometry mismatch")
    log = (current / "log.txt").read_text(encoding="utf-8", errors="replace")
    extents = set(re.findall(r"Planar reflection target: (\d+)x(\d+)", log))
    require(len(extents) == 1, "Missing or ambiguous planar resolution")
    extent = list(map(int, extents.pop()))
    result = distribution(*images, reflected, direct, extent)
    for row in result["thresholds"].values():
        require(row["oneTexel"] > row["direct"], "Response does not localize to the reflected actor")
    return dict(asset=digest(asset), inputs=[digest(lit), digest(unlit)], planeY=rig["planeY"],
                frames=frames, mesh=mesh, target=extent, result=result)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("asset", "lit", "unlit", "current", "control", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    report = audit(args.asset, args.lit, args.unlit, args.current, args.control)
    with args.output.open("xb") as file:
        file.write(_json(report))


if __name__ == "__main__":
    main()
