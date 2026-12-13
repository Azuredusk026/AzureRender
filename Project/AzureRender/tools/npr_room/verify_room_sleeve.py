"""Audit selected cloth faces from a complete Player pose trace."""

import argparse
import json
from pathlib import Path

import numpy as np

from tools.build_face_sdf import parse_glb
from tools.npr_room.garment_orientation import orientation, signed_area
from tools.npr_room.room_seat_contact import Skin, crossing_mask
from tools.npr_room.room_seat_support import load_triangles
from tools.npr_room.room_sleeve import CONFIG, sleeve_mask
from tools.npr_room.verify_room_seated_actions import CHAIR, TriangleGrid, cells, matrix, reconstruct


def self_crossings(points, faces, groups):
    """Count transversal intersections, excluding faces incident on a shared seam."""
    mesh = points[faces]
    keys, indices = cells(mesh)
    order = np.argsort(keys)
    keys, indices = keys[order], indices[order]
    starts = np.searchsorted(keys, keys)
    counts = np.arange(len(keys)) - starts
    i = np.repeat(indices, counts)
    j = indices[np.arange(len(i)) + np.repeat(starts - (counts.cumsum() - counts), counts)]
    low, high = mesh.min(1), mesh.max(1)
    overlap = ((low[i] <= high[j]) & (low[j] <= high[i])).all(1)
    pairs = np.minimum(i, j) * len(mesh) + np.maximum(i, j)
    i, j = np.divmod(np.unique(pairs[overlap]), len(mesh))
    seams = groups[faces]
    distinct = ~(seams[i, :, None] == seams[j, None, :]).any((1, 2))
    a, b = mesh[i[distinct]], mesh[j[distinct]]
    return int(np.count_nonzero(crossing_mask(a, b) | crossing_mask(b, a)))


def check(assets, trace, clip):
    jacket = Skin(*parse_glb(assets / "heroine/jacket.glb"))
    chair = TriangleGrid(load_triangles(assets / "meshes/6b243847509b88c46a212517e0b30f36.glb"))
    movable = sleeve_mask(jacket, json.loads(CONFIG.read_bytes())["bones"])
    faces = jacket.triangles[movable[jacket.triangles].any(axis=1)]
    rest = jacket.position[:, :3]
    _, first, groups = np.unique(rest.round(6), axis=0, return_index=True, return_inverse=True)
    groups = groups.reshape(-1)
    other = first[groups]
    names = jacket.mesh["extras"]["targetNames"]
    corrections = {name: jacket.rows(target["POSITION"], 3) for name, target in
                   zip(names, jacket.primitive["targets"], strict=True) if name.startswith("sleeve-area-")}
    if not corrections:
        raise ValueError("No sleeve shapes in this mesh")
    rows = []
    with trace.open(encoding="utf8") as stream:
        for line in stream:
            record = json.loads(line)
            nodes = record["nodes"]
            node = nodes.get("heroine-jacket")
            if not node or node["animation"]["clip"] != clip:
                continue
            points = reconstruct(jacket, node)
            world = np.tile(np.eye(4), (len(jacket.doc["nodes"]), 1, 1))
            for joint in node["joints"]:
                world[joint["index"]] = matrix(joint["world"])
            maps = jacket.vertex_maps(world)[:, :3, :3]
            weights, = node["morphs"].values()
            used = [k for k in corrections if weights[k]]
            delta = sum((corrections[k] * weights[k] for k in used), start=np.zeros_like(rest))
            original = points - np.einsum("ijk,ik->ij", maps, delta)
            axis, area = orientation(rest, faces, maps)
            inversions = [int(np.sum((signed_area(p, faces, axis) < 0.) & (area > 1.e-10)))
                          for p in (original, points)]
            seat = np.linalg.inv(matrix(nodes[CHAIR]["joints"][0]["world"]))
            local = points @ seat[:3, :3].T + seat[:3, 3]
            error = max(float(np.linalg.norm(points[v["index"]] - v["world"])) for v in node["vertices"])
            separation = np.linalg.norm((points - points[other])[movable], axis=1).max()
            rows.append(dict(frame=record["frame"], seconds=node["animation"]["seconds"],
                             inversions=inversions, active=len(used), positionError=error,
                             seamGap=float(separation), chair=chair.crossings(local[jacket.triangles]),
                             selfPairs=[self_crossings(p, faces, groups) for p in (original, points)]))
    if not rows or any(b["frame"] != a["frame"]+1 for a, b in zip(rows, rows[1:])):
        raise ValueError("Missing or discontinuous clip trace")
    return dict(clip=clip, faces=len(faces), samples=len(rows), targets=len(corrections),
                seamCopies=int(np.sum((other != np.arange(len(rest))) & movable)),
                maxPositionError=max(r["positionError"] for r in rows),
                maxSeamGap=max(r["seamGap"] for r in rows), maxActive=max(r["active"] for r in rows),
                chairPairs=sum(r["chair"] for r in rows),
                inversions=np.sum([r["inversions"] for r in rows], axis=0).tolist(),
                selfPairs=np.sum([r["selfPairs"] for r in rows], axis=0).tolist(), frames=rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("assets", type=Path)
    parser.add_argument("trace", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--clip", type=int, required=True)
    parser.add_argument("--frames", type=int, required=True)
    args = parser.parse_args()
    report = check(args.assets, args.trace, args.clip)
    with args.report.open("x", encoding="utf8") as output:
        json.dump(report, output, indent=2)
    print({k: v for k, v in report.items() if k != "frames"})
    if (report["samples"] != args.frames or report["maxPositionError"] > 1.e-5
            or report["maxSeamGap"] > 1.e-5 or report["inversions"][1] or report["chairPairs"]
            or report["selfPairs"][1] > report["selfPairs"][0]):
        raise SystemExit("Sleeve verification failed. Inspect per-frame diagnostics.")
