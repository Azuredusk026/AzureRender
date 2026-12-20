"""Validate the paired ring and foliage instances before restoring their shared height."""
import argparse
import copy
import json
from pathlib import Path

import numpy as np

from .atrium_lighting_profile import digest, read, require, world_transform
from .atrium_structure_probe import data
from .atrium_surface_layers import fingerprint

INSTANCES = 16
RING = "9421bd613a7b67adcff97c60f0c11074a43a5048dddec13aba7a0addd29dfc55"
FOLIAGE = "f49241affe70aa6440de7724819a3a38ce448768193101e532a3e9ca2fa8322e"
MODELS = {
    "content-central/mesh-cf26c4b2d51c2680.glb": "499813b1061d131c55ffa0c584a593297c92470a81260e1fc5059b51236387f7",
    "content-central/mesh-14c5595575958351.glb": "32feef8a0c868bcfd61a35b7fa77210a0e16d4d8195c9f25eb4cac0bcec3c086",
    "content-back/details/native-f8f25c937ac17772.glb": "499813b1061d131c55ffa0c584a593297c92470a81260e1fc5059b51236387f7",
    "content-back/details/native-168e220e6b1ce3cb.glb": "32feef8a0c868bcfd61a35b7fa77210a0e16d4d8195c9f25eb4cac0bcec3c086",
}


def read_post(folder, record, event, instance, width):
    post = record["post"][instance]
    require(post["stride"] == width*4, "Post-transform vertex stride changed")
    name = f"{event}-post{instance}"
    raw = data(folder, post["positions"], name+".bin")
    vertices = np.frombuffer(raw, dtype="<f4").reshape(-1, width)
    indices = np.frombuffer(data(folder, post["indices"], name+".ib"), dtype="<u2")
    require(len(indices) == post["count"] and 0 < len(indices) and int(indices.max()) < len(vertices),
            "Post-transform index extent changed")
    return vertices[:int(indices.max())+1, :4]


def projection(points, camera, jitter, post):
    clip = np.c_[points-camera[44, :3], np.ones(len(points))] @ camera[32:36]
    clip[:, :2] += clip[:, 3:]*jitter[19, 2:]*[-2, 2]
    require(clip.shape == post.shape and np.isfinite(clip).all()
            and np.all(np.abs(clip[:, 3]) > 1.e-6) and np.all(np.abs(post[:, 3]) > 1.e-6), "Invalid projection")
    delta = np.linalg.norm((clip[:, :2]/clip[:, 3:] - post[:, :2]/post[:, 3:])*[1280, 720], axis=1)
    return np.percentile(delta, [50, 95, 100]).tolist()


def capture(scan, spaces):
    ring = read(scan/"receipt.json")["events"]["5677"]
    leaves = read(spaces/"receipt.json")["events"]["7538"]
    require(fingerprint(ring) == RING and fingerprint(leaves) == FOLIAGE
            and len(ring["post"]) == len(leaves["post"]) == INSTANCES, "Different instance draw")

    def unpack(entry, key):
        return np.frombuffer(data(spaces, entry, "7538-"+key), "<f4").reshape(-1, 4)

    buffers = leaves["stages"]["7538-vs"]["buffers"]
    camera, jitter, objects = [unpack(buffers[str(i)], f"vs{i}.cb") for i in (1, 2, 3)]
    position = unpack(leaves["vertex"]["0"][4], "draw.0.vb")[:, :3]
    local = np.c_[position, np.ones(len(position))]
    inverse = np.linalg.inv(camera[32:36].astype(float))

    def world(post):
        clip = post.astype(float)
        clip[:, :2] -= clip[:, 3:]*jitter[19, 2:]*[-2, 2]
        values = clip @ inverse
        require(np.max(abs(values[:, 3]-1)) < .0001, "Invalid homogeneous point")
        return values[:, :3]+camera[44, :3]

    result = []
    for i in range(INSTANCES):
        matrix = objects[i*16:i*16+4]
        post = read_post(scan, leaves, 7538, i, 24)
        centers = world(read_post(scan, ring, 5677, i, 26))
        center = (centers.min(0)+centers.max(0))*.5
        deviation = np.linalg.norm(world(post)-local @ matrix[:, :3], axis=1)
        require(np.max(np.abs(center[[0, 2]]-matrix[3, [0, 2]])) < .0001 and deviation.max() < .003,
                "Ring and leaves do not share the expected placement")
        result.append((matrix, post, float(deviation.max())))
    return result, camera, jitter, local


def pairs(scene, roles):
    assets = {r["id"]: r["asset"] for r in scene["resources"] if "asset" in r}
    require(len(assets) == sum("asset" in r for r in scene["resources"]), "Duplicate resource")
    nodes = {n["id"]: n for n in scene["nodes"]}
    require(len(nodes) == len(scene["nodes"]), "Duplicate node")
    grouped = {}
    for entry in nodes.values():
        asset = assets.get(entry.get("resourceId"))
        if asset not in roles:
            continue
        parent, role = entry["parentId"], roles[asset]
        require(parent in nodes and "azure.rigid-body" not in entry["components"]
                and role not in grouped.setdefault(parent, {}), "Ambiguous or colliding foliage")
        grouped[parent][role] = entry["id"]
    result = {}
    for parent, parts in grouped.items():
        require(set(parts) == {"ring", "leaves"}, "Incomplete foliage pair")
        ring, leaves = nodes[parts["ring"]], nodes[parts["leaves"]]
        before = world_transform(scene, leaves)
        require(np.max(abs(world_transform(scene, ring)-before)) < .00001, "Mismatched pair")
        before[0] *= -1
        result[parent] = [parts["ring"], parts["leaves"]], before
    return result


def relocate(scene, rows):
    result = copy.deepcopy(scene)
    nodes = {item["id"]: item for item in result["nodes"]}
    require(len(nodes) == len(scene["nodes"]), "Duplicate node")
    seen = set()
    for row in rows:
        dy = row["deltaY"]
        require(np.isfinite([dy, row["sourceY"]]).all() and abs(dy) < .35 and len(row["targets"]) == 2,
                "Invalid measured height correction")
        parent = nodes[row["parent"]]
        affine = world_transform(scene, parent)[:3, :3]
        require(abs(np.linalg.det(affine)) > 1.e-8, "Singular parent")
        inverse = np.linalg.inv(affine)
        for key in row["targets"]:
            node = nodes[key]
            require(key not in seen and node["parentId"] == parent["id"]
                    and "azure.rigid-body" not in node["components"], "Duplicate, reparented or physical target")
            seen.add(key)
            prior = world_transform(scene, node)
            transform = node["components"]["azure.transform"]["data"]
            transform["translation"] = (transform["translation"]+inverse @ [0., dy, 0.]).tolist()
            expected = prior.copy()
            expected[1, 3] = row["sourceY"]
            require(np.max(abs(world_transform(result, node)-expected)) < .00001, "Local-space height mismatch")
    return result


def build(project, scene, scan, spaces):
    roles = {}
    for key, expected in MODELS.items():
        path = project/key
        require(digest(path) == expected, "Unverified foliage geometry")
        identifier = read(project/(key+".azmeta"))["id"]
        require(identifier not in roles, "Duplicate foliage model")
        roles[identifier] = "ring" if expected == MODELS["content-central/mesh-cf26c4b2d51c2680.glb"] else "leaves"
    candidates = pairs(scene, roles)
    instances, camera, jitter, position = capture(scan, spaces)
    rows = []
    for i, (matrix, post, deviation) in enumerate(instances):
        target = matrix.T.astype(float)
        matches = []
        for key, (nodes, prior) in candidates.items():
            delta = target-prior
            dy = float(delta[1, 3])
            delta[1, 3] = 0
            if np.max(abs(delta)) < .0001:
                matches.append((key, nodes, dy, prior))
        require(len(matches) == 1, "Missing or ambiguous placement")
        parent, nodes, dy, before = matches[0]
        old = projection(position @ before.T[:, :3], camera, jitter, post)
        new = projection(position @ matrix[:, :3], camera, jitter, post)
        require(all(a > b for a, b in zip(old, new, strict=True)) and new[1] < .1, "Unverified projection")
        rows.append(dict(instance=i, parent=parent, targets=nodes, deltaY=dy, sourceY=float(matrix[3, 1]),
                         maxDeviation=deviation, before=old, after=new))
        del candidates[parent]
    # Keep plants outside the captured draw at their authored transforms.
    return relocate(scene, rows), dict(assets=MODELS, rows=rows, unmeasured=sorted(candidates))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("project", "scene", "scan", "spaces", "output"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    scene, proof = build(args.project, read(args.scene), args.scan, args.spaces)
    args.output.mkdir(parents=True, exist_ok=False)
    for name, result in (("foliage.azurelevel", scene), ("placement.json", proof)):
        with (args.output/name).open("x", encoding="utf-8") as stream:
            json.dump(result, stream, ensure_ascii=False, indent=2, allow_nan=False)
            stream.write("\n")


if __name__ == "__main__":
    main()
