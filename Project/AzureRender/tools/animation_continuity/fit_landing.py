"""Fit public single-skin jumping clips to a support plane without changing the source file."""
import argparse
import hashlib
import json
from pathlib import Path
import sys

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from humanoid_contract import parents_from_children
from humanoid_showcase.geometry import Source
from retarget_animation import quaternion, rotation, world_matrices


def select(mesh, graph, skeleton):
    # These GLBs have one skin and one primitive per mesh, in the loader's vertex order.
    source = Source(mesh if isinstance(mesh, bytes) else mesh.read_bytes())
    nodes = source.g["nodes"]
    names = {n["name"]: i for i, n in enumerate(nodes) if "name" in n}
    joints = {name: names[path.split("/")[-1]] for name, path in skeleton.items()}
    offset = 0
    for part in source.g["meshes"]:
        primitive, = part["primitives"]
        attrs = primitive["attributes"]
        if part["name"].endswith("_Feet"):
            break
        offset += source.g["accessors"][attrs["POSITION"]]["count"]
    else:
        raise ValueError("Missing footwear")
    pos, ids, weights = [source.array(attrs[k]) for k in ("POSITION", "JOINTS_0", "WEIGHTS_0")]
    skin = source.g["skins"][0]["joints"]
    rules = graph["footPlant"]["soleFootprint"]
    soles = {}
    for label, leg in zip(("left", "right"), graph["footPlant"]["legs"], strict=True):
        indices = [skin.index(names[n]) for n in (leg["joints"][-1], leg["toe"])]
        supported = (weights * np.isin(ids, indices)).sum(axis=1) >= rules["minimumWeight"]
        bottom = pos[:, 1] <= pos[supported, 1].min() + rules["bindBand"]
        soles[label] = (offset + np.flatnonzero(supported & bottom)).tolist()
    return joints, soles


def unit(v):
    length = np.linalg.norm(v)
    if length < 1e-8:
        raise ValueError("Degenerate target or bend plane")
    return v / length


def align(before, after):
    u, v = unit(before), unit(after)
    x, y, z = np.cross(u, v)
    skew = np.array([[0., -z, y], [z, 0., -x], [-y, x, 0.]])
    if np.dot(u, v) < -.999999:
        raise ValueError("Inverted limb")
    return np.eye(3) + skew + skew @ skew / (1 + np.dot(u, v))


def solve(world, parent, chain, target, orientation):
    """Keep the two bone lengths, project the authored knee into the target plane."""
    thigh, calf, ankle = chain
    hip, knee, foot = (world[i][:3, 3] for i in chain)
    reach = np.linalg.norm(target - hip)
    a, b = np.linalg.norm(knee - hip), np.linalg.norm(foot - knee)
    if not abs(a - b) < reach < a + b:
        raise ValueError(f"Unreachable foot at distance {reach:.4f}, maximum {a+b:.4f}")
    axis = unit(target - hip)
    pole = unit((knee - hip) - np.dot(knee - hip, axis) * axis)
    along = (a*a - b*b + reach*reach) / (2*reach)
    new_knee = hip + along * axis + np.sqrt(max(0., a*a - along*along)) * pole
    upper = align(knee - hip, new_knee - hip) @ rotation(world[thigh])
    lower = align(foot - knee, target - new_knee) @ rotation(world[calf])
    return (quaternion(rotation(world[parent[thigh]]).T @ upper),
            quaternion(upper.T @ lower), quaternion(lower.T @ orientation))


def keys(source, name):
    clip, = [c for c in source.g["animations"] if c["name"] == name]
    if len({s["input"] for s in clip["samplers"]}) != 1:
        raise ValueError("A shared time grid is required per clip")
    result = {}
    for channel in clip["channels"]:
        target = channel["target"]
        slot = ("translation", "rotation", "scale").index(target["path"])
        sample = clip["samplers"][channel["sampler"]]
        if sample.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError("Expected linear keys")
        result[target["node"], slot] = source.array(sample["output"])
    return result


def pose(rest, parent, tracks, frame):
    local = [list(row) for row in rest]
    for (joint, kind), data in tracks.items():
        local[joint][kind] = data[frame]
    return world_matrices(local, parent)


def soles(source, selection):
    """Skin the selected soles using the exact vertex set from the raster trace."""
    offset = 0
    indices = selection["soles"]["left"] + selection["soles"]["right"]
    for mesh in source.g["meshes"]:
        primitive, = mesh["primitives"]
        attrs = primitive["attributes"]
        count = source.g["accessors"][attrs["POSITION"]]["count"]
        if offset <= min(indices) and max(indices) < offset + count:
            break
        offset += count
    else:
        raise ValueError("Sole selection must belong to one primitive")
    points = np.array(indices) - offset
    pos = np.column_stack((source.array(attrs["POSITION"])[points], np.ones(len(points))))
    weights = source.array(attrs["WEIGHTS_0"])[points]
    slots = source.array(attrs["JOINTS_0"])[points]
    inverse = source.inverse_bind()
    joints = source.g["skins"][0]["joints"]
    left = len(selection["soles"]["left"])

    def minimum(world):
        matrices = np.asarray(world)[joints] @ inverse
        y = np.einsum("nkj,nj,nk->n", matrices[slots, 1, :], pos, weights)
        return [y[:left].min(), y[left:].min()]
    return minimum


def fit(content, selection, floor):
    if hashlib.sha256(content).hexdigest() != selection['sha256'] or not np.isfinite(floor):
        raise ValueError('Invalid support plane or asset fingerprint')
    result = bytearray(content)
    source = Source(result)
    # Source normally exposes a detached buffer. Update only the new GLB's binary chunk.
    source.buffers[0] = memoryview(result)[len(result)-len(source.buffers[0]):]
    nodes = source.g["nodes"]
    parent = parents_from_children(nodes)
    rest = [(node.get("translation", [0]*3), node.get("rotation", [0, 0, 0, 1]),
             node.get("scale", [1]*3)) for node in nodes]
    names = selection["joints"]
    chains = [[names[side + part] for part in ("UpperLeg", "LowerLeg", "Foot", "Toes")]
              for side in ("left", "right")]
    minimum = soles(source, selection)
    idle = keys(source, "idle")
    stance = pose(rest, parent, idle, 0)
    levels = minimum(stance)
    report = {}
    for name in ("jump-air", "jump-land"):
        tracks = keys(source, name)
        planting = name == "jump-land"
        hips = names["hips"]
        before, after = [], []
        for i in range(len(tracks[hips, 0])):
            original = pose(rest, parent, tracks, i)
            before.append(minimum(original))
            if planting:
                # Keep the pelvis within reach of the stance at touchdown.
                excess = max(0., original[hips][1, 3] - stance[hips][1, 3])
                tracks[hips, 0][i] -= np.linalg.solve(original[parent[hips]][:3, :3], [0, excess, 0])
            world = pose(rest, parent, tracks, i)
            for leg, chain in enumerate(chains):
                ankle, toe = chain[2:]
                if planting:
                    target = stance[ankle][:3, 3].copy()
                    target[1] += floor - levels[leg]
                    orientation = rotation(stance[ankle])
                    tracks[toe, 1][i] = idle[toe, 1][0]
                else:
                    if before[-1][leg] >= floor:
                        continue
                    target = world[ankle][:3, 3].copy()
                    target[1] += floor - before[-1][leg]
                    orientation = rotation(world[ankle])
                rotations = solve(world, parent, chain[:3], target, orientation)
                for joint, q in zip(chain[:3], rotations, strict=True):
                    original_q = tracks[joint, 1][i]
                    tracks[joint, 1][i] = q if np.dot(q, original_q) > 0 else -q
            after.append(minimum(pose(rest, parent, tracks, i)))
        report[name] = dict(before=np.round(before, 6).tolist(), after=np.round(after, 6).tolist())
    return bytes(result), report

def fit_bytes(content, rig, floor):
    joints, groups = select(content, rig, rig["bones"])
    selection = dict(sha256=hashlib.sha256(content).hexdigest(), joints=joints, soles=groups)
    return fit(content, selection, floor)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mesh", type=Path)
    parser.add_argument("rig", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--plane", required=True, type=float, help="Model-space sole support plane in metres")
    args = parser.parse_args()
    candidate, _ = fit_bytes(args.mesh.read_bytes(), json.loads(args.rig.read_bytes()), args.plane)
    with args.output.open("xb") as stream:
        stream.write(candidate)
    print(hashlib.sha256(candidate).hexdigest())
