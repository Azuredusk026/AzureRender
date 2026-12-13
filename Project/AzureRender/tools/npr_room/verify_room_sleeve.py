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


def layer_crossings(skin, node, triangles):
    """Resolve a static-topology inner layer from the same Player joint sample."""
    if node["morphs"]:
        points = reconstruct(skin, node)
    else:
        world = np.tile(np.eye(4), (len(skin.doc["nodes"]), 1, 1))
        required = {skin.joints[i] for i in np.unique(skin.slots[skin.weights > 0])}
        for joint in node["joints"]:
            world[joint["index"]] = matrix(joint["world"])
            required.discard(joint["index"])
        if required:
            raise ValueError(f"Missing inner layer joints: {required}")
        points = skin.vertices(world)
    return TriangleGrid(points[skin.triangles]).crossings(triangles)


def normal_disagreements(points, faces, maps, normals):
    """Count face centroids whose interpolated shading normal faces inward."""
    transformed = np.einsum("ijk,ik->ij", maps, normals)
    length = np.linalg.norm(transformed, axis=1)
    if not np.isfinite(length).all() or np.any(length[faces] < 1.e-8):
        raise ValueError("Invalid skinned sleeve normal")
    unit = transformed / length[:, None]
    a, b, c = points[faces].transpose(1, 0, 2)
    winding = np.sign(np.linalg.det(maps[faces].mean(axis=1)))
    geometric = np.cross(b-a, c-a) * winding[:, None]
    return int(np.sum(np.sum(geometric*unit[faces].mean(1), axis=1) < 0))


def check(assets, trace, clip, *, layers=False):
    jacket = Skin(*parse_glb(assets / "heroine/jacket.glb"))
    chair = TriangleGrid(load_triangles(assets / "meshes/6b243847509b88c46a212517e0b30f36.glb"))
    movable = sleeve_mask(jacket, json.loads(CONFIG.read_bytes())["bones"])
    faces = jacket.triangles[movable[jacket.triangles].any(axis=1)]
    rest = jacket.position[:, :3]
    _, first, groups = np.unique(rest.round(6), axis=0, return_index=True, return_inverse=True)
    groups = groups.reshape(-1)
    other = first[groups]
    names = jacket.mesh["extras"]["targetNames"]
    normal = jacket.rows(jacket.primitive["attributes"]["NORMAL"], 3)
    offsets = {name: jacket.rows(target["NORMAL"], 3) for name, target in
               zip(names, jacket.primitive["targets"], strict=True) if "NORMAL" in target}
    inner = {part: Skin(*parse_glb(assets / f"heroine/{part}.glb")) for part in
             (("body", "top") if layers else ())}
    panel = json.loads(CONFIG.read_bytes())["contact"]["target"] + "-panel"
    region = movable
    if panel in names:
        target = jacket.primitive["targets"][names.index(panel)]
        region = np.linalg.norm(jacket.rows(target["POSITION"], 3), axis=1) > 1.e-7
    selected = faces[region[faces].any(1)]
    edges = np.unique(np.sort(np.vstack((selected[:, :2], selected[:, 1:], selected[:, ::2])), 1), axis=0)
    i, j = edges.T
    lengths = np.linalg.norm(rest[i]-rest[j], axis=1)
    valid = lengths > 1.e-6
    previous = velocity = None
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
            shading = sum((value*weights[name] for name, value in offsets.items() if weights[name]),
                          start=normal.astype(float))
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
            strain = np.linalg.norm(points[i]-points[j], axis=1)[valid] / lengths[valid] - 1.
            step = points[region] - previous if previous is not None else None
            jitter = step - velocity if velocity is not None else None
            previous, velocity = points[region], step
            rows.append(dict(frame=record["frame"], seconds=node["animation"]["seconds"],
                             opposedNormals=normal_disagreements(points, faces, maps, shading),
                             panelWeight=weights.get(panel, 0.),
                             meanAbsStrain=float(np.abs(strain).mean()),
                             maxAbsStrain=float(np.abs(strain).max()),
                             maxStep=float(np.linalg.norm(step, axis=1).max()) if step is not None else 0.,
                             maxSecondDifference=float(np.linalg.norm(jitter, axis=1).max()) if jitter is not None else 0.,
                             layers={part: layer_crossings(skin, nodes["heroine-"+part], points[faces])
                                     for part, skin in inner.items()},
                             inversions=inversions, active=len(used), positionError=error,
                             seamGap=float(separation), chair=chair.crossings(local[jacket.triangles]),
                             selfPairs=[self_crossings(p, faces, groups) for p in (original, points)]))
    if not rows or any(b["frame"] != a["frame"]+1 for a, b in zip(rows, rows[1:])):
        raise ValueError("Missing or discontinuous clip trace")
    return dict(clip=clip, faces=len(faces), samples=len(rows), targets=len(corrections),
                opposedNormals=sum(r["opposedNormals"] for r in rows),
                panelEdges=int(valid.sum()), panelFrames=sum(r["panelWeight"] > 0 for r in rows),
                meanAbsStrain=float(np.mean([r["meanAbsStrain"] for r in rows])),
                maxAbsStrain=max(r["maxAbsStrain"] for r in rows),
                maxStep=max(r["maxStep"] for r in rows),
                maxSecondDifference=max(r["maxSecondDifference"] for r in rows),
                layerPairs={part: sum(r["layers"][part] for r in rows) for part in inner},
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
    parser.add_argument("--layers", action="store_true")
    args = parser.parse_args()
    report = check(args.assets, args.trace, args.clip, layers=args.layers)
    with args.report.open("x", encoding="utf8") as output:
        json.dump(report, output, indent=2)
    print({k: v for k, v in report.items() if k != "frames"})
    if (report["samples"] != args.frames or report["maxPositionError"] > 1.e-5
            or report["maxSeamGap"] > 1.e-5 or report["inversions"][1] or report["chairPairs"]
            or report["selfPairs"][1] > report["selfPairs"][0]):
        raise SystemExit("Sleeve verification failed. Inspect per-frame diagnostics.")
