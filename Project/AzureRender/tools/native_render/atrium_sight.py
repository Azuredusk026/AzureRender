"""Measure camera travel and line of sight against an authored static collider."""
import argparse
import json
import math
from pathlib import Path

import numpy as np

from endfield_native.mesh_uv import _read
from endfield_native.verify_atrium_rail import segment_clearance
from retarget_animation import read_glb


def world_mesh(path):
    """Read one indexed, world-space GLB mesh with identity node transform."""
    doc, chunks = read_glb(path)
    node, = doc["nodes"]
    if node.get("mesh") != 0 or set(node) - {"name", "mesh"}:
        raise ValueError("Expected a single identity mesh node")
    primitive, = doc["meshes"][0]["primitives"]
    if primitive.get("mode", 4) != 4:
        raise ValueError("Expected triangle primitives")
    binary, = (data for kind, data in chunks if kind == 0x004E4942)
    vertices = _read(doc, binary, primitive["attributes"]["POSITION"], "VEC3", (5126,))
    indices = _read(doc, binary, primitive["indices"], "SCALAR", (5123, 5125))
    return vertices[indices.reshape(-1, 3)]


def measure_sight(rows, triangles, target, heights):
    """Sample an actor's central vertical axis in metres, using real camera poses."""
    points = np.asarray(triangles, dtype=float)
    if (points.ndim != 3 or points.shape[1:] != (3, 3) or not len(points)
            or not np.isfinite(points).all()):
        raise ValueError("Expected a finite static triangle mesh in world space")
    if not rows or not heights or any(not math.isfinite(h) or h < 0 for h in heights):
        raise ValueError("Expected frames and non-negative finite sample heights")
    bounds = points.min(axis=1), points.max(axis=1)
    hits = np.zeros(len(heights), dtype=int)
    max_lag = 0.0
    nearest = math.inf
    for row in rows:
        actor, = [item for item in row["characters"] if item["node"] == target]
        eye, anchor, feet = (np.asarray(v, dtype=float)
                             for v in (row["camera"], row["target"], actor["position"]))
        if any(p.shape != (3,) or not np.isfinite(p).all() for p in (eye, anchor, feet)):
            raise ValueError("Invalid camera or actor position")
        max_lag = max(max_lag, math.dist(feet[::2], anchor[::2]))
        nearest = min(nearest, math.dist(eye, anchor))
        for i, height in enumerate(heights):
            sample = feet + [0, height, 0]
            hits[i] += segment_clearance(eye, sample, points, bounds, .1) < 1e-6
    return dict(frames=len(rows), heightsM=list(heights), blockedFrames=hits.tolist(),
                peakHorizontalLagM=max_lag, minimumEyeDistanceM=nearest)


def edge_response(vertical_fov, aspect, yaw_step, fade):
    """Estimate the entering edge's displacement during a pure yaw, in UV units."""
    if not all(math.isfinite(x) for x in (vertical_fov, aspect, yaw_step, fade)):
        raise ValueError("Non-finite projection or falloff")
    if not (0 < vertical_fov < math.pi and aspect > 0 and 0 < fade <= 1):
        raise ValueError("Invalid projection or falloff")
    half_width = math.tan(vertical_fov / 2) * aspect
    half_angle = math.atan(half_width)
    if abs(yaw_step) > 2 * half_angle:
        raise ValueError("No shared field of view")
    distance = (half_width - math.tan(half_angle - abs(yaw_step))) / (2 * half_width)
    return dict(edgeTravelUv=distance, edgeWeight=min(1, distance / fade))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mesh", type=Path, help="Collider GLB in world metres")
    parser.add_argument("report", type=Path)
    parser.add_argument("--actor", required=True)
    parser.add_argument("--heights", type=float, nargs="+", required=True)
    args = parser.parse_args()
    report = json.loads(args.report.read_bytes())
    mesh = world_mesh(args.mesh)
    result = measure_sight(report["routeFrames"], mesh, args.actor, args.heights)
    print(json.dumps(result, allow_nan=False))
