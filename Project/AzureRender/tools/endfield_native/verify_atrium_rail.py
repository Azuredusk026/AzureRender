"""Measure the rendered boom, lens travel and capsule clearance on the atrium rail route."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path

import numpy as np
from endfield_native.mesh_uv import _read
from retarget_animation import read_glb


def dot(a, b):
    return np.sum(a * b, axis=-1)


def fraction(num, den):
    return np.divide(num, den, out=np.zeros_like(num, dtype=float), where=abs(den) > 1e-18)


def segment_clearance(start, end, triangles, bounds, margin):
    """Minimum segment-to-triangle distance, capped at margin. All inputs are world metres."""
    lo, hi = bounds
    nearby = ((lo <= np.maximum(start, end) + margin) &
              (hi >= np.minimum(start, end) - margin)).all(axis=1)
    tri = triangles[nearby]
    if not len(tri):
        return margin
    line = end - start
    length2 = dot(line, line)
    edges = np.roll(tri, -1, axis=1) - tri
    normal = np.cross(edges[:, 0], -edges[:, 2])
    area2 = dot(normal, normal)

    def inside(points):
        return (dot(np.cross(edges, points[:, None, :] - tri), normal[:, None, :]) >= -1e-12).all(axis=1)

    height = dot(start - tri[:, 0], normal)
    rate = dot(line, normal)
    t = fraction(-height, rate)
    if ((abs(rate) > 1e-12) & (t >= 0) & (t <= 1) & inside(start + t[:, None] * line)).any():
        return 0.0

    best = margin**2
    edge2 = dot(edges, edges)
    for point in (start, end):
        h = dot(point - tri[:, 0], normal)
        mask = inside(point - fraction(h, area2)[:, None] * normal) & (area2 > 1e-18)
        best = min(best, fraction(h*h, area2)[mask].min(initial=best))
        offset = point - tri
        u = np.clip(fraction(dot(offset, edges), edge2), 0, 1)
        delta = offset - u[:, :, None] * edges
        best = min(best, dot(delta, delta).min())
    if length2 > 0:
        offset = start - tri
        a = dot(edges, line)
        b = dot(offset, line)
        c = dot(offset, edges)
        t = np.clip(-b/length2, 0, 1)
        delta = offset + t[:, :, None] * line
        best = min(best, dot(delta, delta).min())
        det = length2 * edge2 - a*a
        t = fraction(a*c - edge2*b, det)
        u = fraction(length2*c - a*b, det)
        mask = (det > 1e-18) & (t >= 0) & (t <= 1) & (u >= 0) & (u <= 1)
        delta = offset + t[:, :, None]*line - u[:, :, None]*edges
        best = min(best, dot(delta, delta)[mask].min(initial=best))
    return math.sqrt(best)


def collision_meshes(project):
    manifest = json.loads(project.read_bytes())
    mounts = {m["name"]: project.parent / m["path"] for m in manifest["mounts"]}
    stage, name = manifest["startupScene"].split(":/", 1)
    level = json.loads((mounts[stage] / name).read_bytes())
    mesh_paths_by_id = None
    result = {}
    for node in level["nodes"]:
        components = node.get("components", {})
        body = components.get("azure.rigid-body", {}).get("data", {})
        if body.get("shape") != "mesh":
            continue
        reference = body["mesh"]
        if ":/" in reference:
            mount, name = reference.split(":/", 1)
            path = mounts[mount] / name
        else:
            if mesh_paths_by_id is None:
                mesh_paths_by_id = {}
                for root in mounts.values():
                    for metadata in root.rglob("*.glb.azmeta"):
                        identity = json.loads(metadata.read_bytes())["id"]
                        mesh_paths_by_id.setdefault(identity, set()).add(metadata.with_suffix(""))
            path, = mesh_paths_by_id[reference]
        doc, chunks = read_glb(path)
        assert len(doc["nodes"]) == 1 and set(doc["nodes"][0]) <= {"mesh", "name"}
        binary = next(data for kind, data in chunks if kind == 0x004e4942)
        primitive, = doc["meshes"][0]["primitives"]
        xyz = _read(doc, binary, primitive["attributes"]["POSITION"], "VEC3", (5126,))
        idx = _read(doc, binary, primitive["indices"], "SCALAR", (5123, 5125))
        # Match the local ECS transform and Jolt's Rz * Ry * Rx rotation order.
        transform = components["azure.transform"]["data"]
        angles = np.radians(transform.get("rotation", [0, 0, 0]))
        sx, sy, sz = np.sin(angles)
        cx, cy, cz = np.cos(angles)
        rx = np.array([[1, 0, 0], [0, cx, -sx], [0, sx, cx]])
        ry = np.array([[cy, 0, sy], [0, 1, 0], [-sy, 0, cy]])
        rz = np.array([[cz, -sz, 0], [sz, cz, 0], [0, 0, 1]])
        vertices = (xyz * transform.get("scale", [1, 1, 1])) @ (rz @ ry @ rx).T
        vertices += transform.get("translation", [0, 0, 0])
        key = path.name if path.name not in result else f"{path.name}#{node['id']}"
        result[key] = vertices[idx.reshape(-1, 3)]
    return result


def measure(project, report, trajectory, lens_manifest=None):
    meshes = collision_meshes(project)
    all_tri = np.concatenate(list(meshes.values()))
    rail = meshes["native-railing-collision.glb"]
    bounds = (all_tri.min(axis=1), all_tri.max(axis=1))
    rail_bounds = (rail.min(axis=1), rail.max(axis=1))
    data = json.loads(report.read_bytes())
    frames = data["routeFrames"]
    assert [f["frame"] for f in frames] == list(range(1, 541))
    assert data.get("fixedSteps") in (539, 540)
    assert data["replayedActions"] == 187 and not data["scriptErrors"] and not data["presentationErrors"]
    positions, lengths, lost, blocked = [], [], [], []
    clearances = []
    inside_character = []
    last_camera = np.array(frames[0]["camera"])
    with trajectory.open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream)
        writer.writerow(["frame","heroX","heroY","heroZ","yawDeg","grounded","cameraX","cameraY","cameraZ",
                         "targetX","targetY","targetZ","boomM","obstructed","lensSweepM_capped025",
                         "sightlineM_capped025","capsuleAxisToRailM_capped035"])
        for f in frames:
            assert not (f["loadError"] or f["scriptErrors"] or f["presentationErrors"])
            hero = next(c for c in f["characters"] if c["node"] == "hero")
            pos, camera, target = map(np.array, (hero["position"], f["camera"], f["target"]))
            path = segment_clearance(last_camera, camera, all_tri, bounds, .25)
            lens = segment_clearance(camera, camera, all_tri, bounds, .25)
            sight = segment_clearance(target, camera, all_tri, bounds, .25)
            axis = segment_clearance(pos+[0,.3,0], pos+[0,1.5,0], rail, rail_bounds, .35)
            closest = pos.copy()
            closest[1] = np.clip(camera[1], pos[1]+.3, pos[1]+1.5)
            if math.dist(camera, closest) < .3:
                inside_character.append(f["frame"])
            boom = math.dist(camera, target)
            writer.writerow([f["frame"],*pos,hero["rotation"][1],int(hero["grounded"]),*camera,*target,
                             boom,int(f["cameraObstructed"]),path,sight,axis])
            positions.append(pos)
            lengths.append(boom)
            clearances.append([path,sight,axis,lens])
            if not hero["grounded"] and f["frame"] > 1:
                lost.append(f["frame"])
            if f["cameraObstructed"]:
                blocked.append(f["frame"])
            last_camera = camera
    minimum = np.min(clearances, axis=0).tolist()
    offsets = np.array([f["camera"] for f in frames]) - np.array([f["target"] for f in frames])
    yaw = np.rad2deg(np.unwrap(np.arctan2(-offsets[:, 0], offsets[:, 2])))
    manifest = lens_manifest if lens_manifest is not None else report.parent/"frames/capture_manifest.json"
    capture = json.loads(manifest.read_bytes())
    lens = capture["cameraLens"]
    assert lens["projection"] == "perspective" and lens["offsetNdc"] == [0, 0]
    aspect = capture["width"]/capture["height"]
    near_corner = lens["nearPlane"] * math.sqrt(1 + math.tan(lens["verticalFovRadians"]/2)**2 * (1 + aspect**2))
    return dict(frames=len(frames), actions=data["replayedActions"], unsupportedFramesAfterSpawn=lost,
                orbitDegrees=yaw[419]-yaw[299], departureOrbitDegrees=yaw[479]-yaw[419],
                smallestOrbitStepDegrees=float(np.min(np.diff(yaw[299:420]))),
                nearCornerRadiusM=near_corner, postReleaseDriftM=math.dist(positions[284], positions[418]),
                lensInsideControlledCapsule=inside_character,
                diagonalXZ=(positions[149]-positions[109])[[0,2]].tolist(),
                slideXZ=(positions[283]-positions[203])[[0,2]].tolist(),
                departureXZ=(positions[509]-positions[419])[[0,2]].tolist(),
                obstructedFrames=len(blocked), firstObstructed=blocked[0], lastObstructed=blocked[-1],
                shortestBoomM=min(lengths), shortestBoomFrame=lengths.index(min(lengths))+1,
                boomAt420M=lengths[419], finalBoomM=lengths[-1],
                minLensSweepM=minimum[0], minSightlineM=minimum[1], minCapsuleAxisToRailM=minimum[2], minLensAtFrameM=minimum[3],
                meshTriangles={k:len(v) for k,v in meshes.items()},
                runtimeSHA256=hashlib.sha256(report.read_bytes()).hexdigest())


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("project", "runtime", "trajectory"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--require-grounded", action="store_true")
    parser.add_argument("--lens-manifest", type=Path, help="Camera manifest from the matched viewport and project")
    args = parser.parse_args()
    result = measure(args.project, args.runtime, args.trajectory, args.lens_manifest)
    print(json.dumps(result, indent=2))
    dx, dz = result["diagonalXZ"]
    assert abs(dx + dz) < .001 and abs(math.hypot(dx, dz) * 60/40 - 1.2) < .001
    assert result["slideXZ"][0] > 1 and abs(result["slideXZ"][1]) < .6
    assert result["departureXZ"][1] > 1
    assert abs(result["orbitDegrees"] - 360) < .5 and abs(result["departureOrbitDegrees"] - 36) < .5
    assert result["smallestOrbitStepDegrees"] > 2.9
    assert 300 < result["firstObstructed"] < result["lastObstructed"] < 420
    assert result["shortestBoomM"] < 1 and result["boomAt420M"] > 3.9
    assert result["minLensSweepM"] > 0 and result["minSightlineM"] > 0
    assert result["minCapsuleAxisToRailM"] >= .299
    if args.require_grounded:
        assert not result["unsupportedFramesAfterSpawn"], result["unsupportedFramesAfterSpawn"]
        assert not result["lensInsideControlledCapsule"], result["lensInsideControlledCapsule"]
        # Every near-plane corner lies within this distance at the recorded aspect and FOV.
        assert result["minLensSweepM"] > result["nearCornerRadiusM"]
        assert result["postReleaseDriftM"] < .01
