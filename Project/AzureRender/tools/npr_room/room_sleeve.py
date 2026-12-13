"""Bake oriented-area corrections into selected jacket clips after contact fitting."""

import argparse
import json
from pathlib import Path

import numpy as np

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.garment_orientation import neighborhood, orientation, predict, relax, signed_area
from tools.npr_room.room_seat_contact import Skin, add_values, change_track, fabric_normals
from tools.retarget_animation import world_matrices


CONFIG = Path(__file__).with_name("room-sleeve.json")
# Mirrors kMorphTargetBudget in assets/MorphTargetData.hpp.
TARGET_BUDGET = 64


def sleeve_mask(skin, bones):
    if (not isinstance(bones, list) or not bones or not all(isinstance(name, str) and name for name in bones)
            or len(set(bones)) != len(bones)):
        raise ValueError("Invalid sleeve bone selection")
    attributes = skin.primitive["attributes"]
    if ("WEIGHTS_1" in attributes or "JOINTS_1" in attributes
            or not np.isfinite(skin.weights).all() or (skin.weights < 0).any()
            or not np.allclose(skin.weights.sum(axis=1), 1., rtol=0., atol=1.e-5)):
        raise ValueError("Expected normalized skinning with at most four influences")
    indices = [i for i, node in enumerate(skin.doc["nodes"]) if node.get("name") in bones]
    selected = np.isin(np.asarray(skin.joints)[skin.slots], indices)
    movable = (selected * skin.weights).sum(axis=1) > .001
    if len(indices) != len(bones) or not movable.any():
        raise ValueError("Missing sleeve skeleton")
    return movable


def correction(skin, pose, movable, graph):
    linear, posed, base = pose[:3]
    offset = np.zeros_like(posed)
    for _ in range(2):
        offset += .8 * predict(skin.position[:, :3], posed + offset, linear, movable, graph)
    for fraction in (.45, .24, .12, .06):
        offset += relax(skin.position[:, :3], posed + offset, linear, skin.triangles, movable,
                        fraction=fraction, iterations=128)
    delta = np.zeros_like(posed)
    delta[movable] = np.linalg.solve(linear[movable], offset[movable, :, None])[:, :, 0]
    if not np.isfinite(delta).all() or np.linalg.norm(delta, axis=1).max() > .12:
        raise ValueError("Sleeve displacement outside contact envelope")
    return delta, fabric_normals(skin, base + delta) - fabric_normals(skin, base)


def fit(skin, clip, times, weights, source, movable, graph):
    if not len(times) or not np.isfinite(times).all() or np.any(np.diff(times) <= 0):
        raise ValueError("Expected strictly increasing contact samples")
    faces = skin.triangles[movable[skin.triangles].any(axis=1)]
    tracks = list(skin.tracks(clip))
    poses = []
    for time, sample in zip(times, weights, strict=True):
        world = world_matrices(skin.local_pose(tracks, float(time)), skin.parents)
        maps = skin.vertex_maps(world)
        linear = maps[:, :3, :3].copy()
        base = np.einsum("i,ijk->jk", sample, source)
        posed = np.einsum("ijk,ik->ij", linear, skin.position[:, :3]+base) + maps[:, :3, 3]
        axis, area = orientation(skin.position[:, :3], faces, linear)
        poses.append((linear, posed, base, axis, area))

    def error(i, offset, minimum=.02):
        linear, posed, _, axis, area = poses[i]
        points = posed + np.einsum("ijk,ik->ij", linear, offset)
        ratio = signed_area(points, faces, axis) / np.maximum(area, 1.e-10)
        return np.maximum(0., minimum - ratio[area > 1.e-10]).max(initial=0.)

    def solve(i):
        result = correction(skin, poses[i], movable, graph)
        if error(i, result[0], 0.):
            raise ValueError(f"Unresolved inverted faces on clip {clip} sample {i}")
        return result

    # Split the interval where interpolated shapes violate oriented area most.
    samples = {0: solve(0)}
    if not any(error(i, samples[0][0]) for i in range(len(times))):
        return samples
    last = len(times)-1
    samples[last] = solve(last)
    intervals = [(0, last)]
    while intervals:
        start, end = intervals.pop()
        worst, split = 0., None
        for i in range(start+1, end):
            alpha = (times[i]-times[start]) / (times[end]-times[start])
            offset = (1-alpha)*samples[start][0] + alpha*samples[end][0]
            score = error(i, offset)
            if score > worst:
                worst, split = score, i
        if split is not None:
            if len(samples) >= TARGET_BUDGET:
                raise ValueError("Exceeded the per-clip shape budget")
            samples[split] = solve(split)
            intervals.extend(((start, split), (split, end)))
    return dict(sorted(samples.items()))


def bake(skin, config=None):
    settings = json.loads(CONFIG.read_bytes()) if config is None else config
    if settings.get("schemaVersion") != 1:
        raise ValueError("Unsupported sleeve configuration")
    if not isinstance(settings["clips"], list) or not all(isinstance(c, str) for c in settings["clips"]):
        raise ValueError("Invalid clip selection")
    selected = set(settings["clips"])
    names = skin.mesh["extras"]["targetNames"]
    count = len(names)
    if any(n.startswith("sleeve-area-") for n in names):
        raise ValueError("Expected a jacket before sleeve fitting")
    animations = skin.doc["animations"]
    if not selected or any(sum(a["name"] == clip for a in animations) != 1 for clip in selected):
        raise ValueError("Missing seated action clips")
    targets = skin.primitive["targets"]
    if (count != len(targets) or len(skin.mesh["weights"]) != count or count >= TARGET_BUDGET
            or "weights" in skin.doc["nodes"][skin.mesh_node]):
        raise ValueError("Unexpected morph count, budget or node override")
    source = np.stack([skin.rows(target["POSITION"], 3) for target in targets])
    movable = sleeve_mask(skin, settings["bones"])
    graph = neighborhood(skin.position[:, :3], settings["neighborhoodMeters"])
    raw = bytearray(skin.binary)
    curves = {}
    for clip, animation in enumerate(animations):
        enabled = animation["name"] in selected
        channels = [c for c in animation["channels"] if c["target"]["path"] == "weights"]
        if not channels and not enabled:
            continue
        channel, = channels
        sampler = animation["samplers"][channel["sampler"]]
        if sampler.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError("Expected linear morph tracks")
        times = skin.rows(sampler["input"], 1).ravel()
        weights = skin.rows(sampler["output"], 1).reshape(len(times), count)
        curves[clip] = sampler["input"], times, weights, len(names), []
        if enabled:
            samples = fit(skin, clip, times, weights, source, movable, graph)
            if len(names) + len(samples) > TARGET_BUDGET:
                raise ValueError("Correction exceeds the mesh morph target budget")
            for row, (delta, normals) in samples.items():
                curves[clip][-1].append(times[row])
                names.append(f"sleeve-area-{clip}-{row}")
                targets.append({"POSITION": add_values(skin.doc, raw, delta, "VEC3"),
                                "NORMAL": add_values(skin.doc, raw, normals, "VEC3")})
    for clip, (accessor, times, original, first, keys) in curves.items():
        weights = np.zeros((len(times), len(names)))
        weights[:, :count] = original
        for column, basis in enumerate(np.eye(len(keys))):
            weights[:, first + column] = np.interp(times, keys, basis)
        change_track(skin.doc, raw, clip, skin.mesh_node, "weights", accessor,
                     weights.ravel(), "SCALAR")
    skin.mesh["weights"].extend([0.] * (len(names)-count))
    skin.doc["buffers"][0]["byteLength"] = len(raw)
    return raw


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--config", type=Path, default=CONFIG)
    args = parser.parse_args()
    if args.output.exists() or args.output.is_symlink():
        parser.error("Choose a fresh output")
    jacket = Skin(*parse_glb(args.source))
    binary = bake(jacket, json.loads(args.config.read_bytes()))
    write_glb(args.output, jacket.doc, binary)
