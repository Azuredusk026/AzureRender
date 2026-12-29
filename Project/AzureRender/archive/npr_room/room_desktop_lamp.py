"""Aim a Room spot light from a registered camera observation."""

from pathlib import Path
from math import atan2, degrees
import argparse
import json

import numpy as np

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest


def _matrix(data):
    return np.array([[data[f"m{row}{column}"] for column in range(4)] for row in range(4)])


def support_point(frame, pixel, height):
    """Project an original camera pixel onto an AzureRender horizontal support."""
    width, height_pixels = frame["width"], frame["height"]
    x, y = pixel
    if not (0 <= x < width and 0 <= y < height_pixels and np.isfinite(height)):
        raise ValueError("A finite support height and an in-frame pixel are required")
    view = _matrix(frame["worldToCamera"])
    projection = _matrix(frame["projection"])
    camera = np.linalg.inv(view)[:3, 3]
    near = np.linalg.solve(projection @ view, [2*x/width-1, 1-2*y/height_pixels, 0, 1])
    if abs(near[3]) <= 1e-10:
        raise ValueError("The source camera has no finite near point")
    ray = near[:3]/near[3] - camera
    if abs(ray[1]) <= 1e-10:
        raise ValueError("The source camera ray does not intersect the support plane")
    scale = (height-camera[1])/ray[1]
    if scale <= 0 or not np.isfinite(scale):
        raise ValueError("The support point must lie in front of the source camera")
    point = camera + scale*ray
    point[2] *= -1
    return point


def aim_at_support(level, light_id, point):
    """Align an existing unparented spot light to a registered support point."""
    light, = [entry for entry in level["lights"] if entry["id"] == light_id]
    node, = [entry for entry in level["nodes"] if entry["id"] == light["nodeId"]]
    if node.get("parentId") or light["shape"]["type"] != "spot":
        raise ValueError("Expected an unparented spot light")
    origin = np.asarray(node["components"]["azure.transform"]["data"]["translation"])
    vector = np.asarray(point) - origin
    distance = np.linalg.norm(vector)
    if not np.isfinite(distance) or not 0 < distance < float(light["radius"]):
        raise ValueError("The spot target must lie within its finite range")
    axis = vector/distance
    old = np.asarray(light["shape"]["direction"])
    angle = degrees(atan2(np.linalg.norm(np.cross(old, axis)), old @ axis))
    light["shape"]["direction"] = axis.tolist()
    return {
        "light": light_id, "target": np.asarray(point).tolist(), "direction": axis.tolist(),
        "distanceMetres": float(distance), "previousAngularErrorDegrees": angle,
    }


def main():
    parser = argparse.ArgumentParser(description="Aim an existing Room spot light using a registered frame")
    parser.add_argument("--level", type=Path, required=True)
    parser.add_argument("--frame", type=Path, required=True)
    parser.add_argument("--pixel", type=float, nargs=2, required=True)
    parser.add_argument("--height", type=float, required=True)
    parser.add_argument("--light", action="append", required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--receipt", type=Path, required=True)
    args = parser.parse_args()
    paths = {path.resolve() for path in (args.level, args.frame, args.output, args.receipt)}
    if len(paths) != 4:
        parser.error("Use separate source, candidate, and receipt paths")
    level = json.loads(args.level.read_bytes())
    frame = json.loads(args.frame.read_bytes())
    target = support_point(frame, args.pixel, args.height)
    adjustments = [aim_at_support(level, identity, target) for identity in args.light]
    write(args.output, level)
    write(args.receipt, {"sourceFrameSHA256": digest(args.frame), "sourceLevelSHA256": digest(args.level),
                         "candidateSHA256": digest(args.output), "pixel": args.pixel, "height": args.height,
                         "adjustments": adjustments})


if __name__ == "__main__":
    main()
