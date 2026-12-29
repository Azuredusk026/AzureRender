"""Bake oriented-area corrections into selected jacket clips after contact fitting."""

import argparse
import json
from pathlib import Path

import numpy as np

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.garment_orientation import (
    contact_envelope, neighborhood, orientation, posed_normal_delta, predict, relax, signed_area,
    transport_edges,
)
from tools.npr_room.room_eye_binding import accessor_rows
from tools.npr_room.room_seat_contact import Skin, add_values, change_track, fabric_normals
from tools.npr_room.room_seat_support import load_triangles
from tools.npr_room.verify_room_seated_actions import TriangleGrid, matrix
from tools.retarget_animation import world_matrices


CONFIG = Path(__file__).with_name("room-sleeve.json")
# Mirrors kMorphTargetBudget in assets/MorphTargetData.hpp.
TARGET_BUDGET = 64


def sleeve_influence(skin, bones):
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
    influence = (selected * skin.weights).sum(axis=1)
    if len(indices) != len(bones) or not (influence > .001).any():
        raise ValueError("Missing sleeve skeleton")
    return influence


def sleeve_mask(skin, bones):
    return sleeve_influence(skin, bones) > .001


def panel_mobility(influence, threshold):
    """Limit edge transport at a panel boundary without pinning area constraints."""
    if type(threshold) not in (int, float) or not .001 < threshold <= 1:
        raise ValueError("Invalid full mobility weight")
    return np.minimum(influence.astype(float)/threshold, 1.)


def measure_contact(skin, clip, times, base, panels, trace, support, settings):
    """Replay joint transforms in support space, checking the sampled TRS track."""
    if (len(times) < 2 or times[0] != 0 or np.any(np.diff(times) <= 0)
            or not np.isfinite(times).all() or support.ndim != 3 or support.shape[1:] != (3, 3)
            or not len(support) or not np.isfinite(support).all()):
        raise ValueError("Expected finite support triangles and samples beginning at zero")
    tracks = list(skin.tracks(clip))
    grid = TriangleGrid(support)
    faces = [skin.triangles[panel[skin.triangles].any(axis=1)] for panel in panels]
    hits = np.zeros((len(times), len(panels)), dtype=int)
    required = {skin.joints[i] for i in np.unique(skin.slots[skin.weights > 0])}
    anchor = min(required)
    sample, previous = 1, None
    with trace.open(encoding="utf8") as stream:
        for line in stream:
            row = json.loads(line)
            nodes = row["nodes"]
            garment = nodes.get(settings["garment"])
            if not garment or garment["animation"]["clip"] != clip:
                continue
            seconds = garment["animation"]["seconds"]
            if (sample >= len(times) or not np.isclose(seconds, times[sample], rtol=0, atol=1.e-5)
                    or (previous is not None and previous+1 != row["frame"])):
                raise ValueError(f"Discontinuous support trace at sample {sample}")
            world = {j["index"]: matrix(j["world"]) for j in garment["joints"]}
            if not required <= world.keys():
                raise ValueError(f"Missing garment joints at sample {sample}")
            source = world_matrices(skin.local_pose(tracks, seconds), skin.parents)
            root = world[anchor] @ np.linalg.inv(source[anchor])
            error = np.max([np.linalg.norm(root @ source[i] - world[i]) for i in required])
            if not np.isfinite(error) or error > 1.e-5:
                raise ValueError(f"Source pose mismatch at sample {sample}: {error}")
            joint, = [j for j in nodes[settings["support"]]["joints"]
                      if j["index"] == settings["supportJoint"]]
            local = np.linalg.inv(matrix(joint["world"])) @ root
            points = skin.vertices(source, base) @ local[:3, :3].T + local[:3, 3]
            if not np.isfinite(points).all():
                raise ValueError(f"Invalid support pose at sample {sample}")
            hits[sample] = [grid.crossings(points[triangles]) for triangles in faces]
            sample += 1
            previous = row["frame"]
    if sample != len(times) or previous is None:
        raise ValueError(f"Incomplete support trace: {sample-1} samples for {len(times)-1} ticks")
    return np.column_stack([contact_envelope(times, h > 0, settings["holdSeconds"],
                                             settings["fadeSeconds"]) for h in hits.T])


def split_contact(skin, raw, source, movable, settings, trace, support):
    """Partition one exclusive contact shape into independently timed panels."""
    names = skin.mesh["extras"]["targetNames"]
    column = names.index(settings["target"])
    clip, = [i for i, a in enumerate(skin.doc["animations"]) if a["name"] == settings["clip"]]
    if (skin.mesh["weights"][column] != 0 or settings["target"]+"-panel" in names
            or set(skin.primitive["targets"][column]) - {"POSITION", "NORMAL"}):
        raise ValueError("Expected a unique position/normal contact target inactive at rest")
    animation = skin.doc["animations"][clip]
    channel, = [c for c in animation["channels"] if c["target"]["path"] == "weights"]
    sampler = animation["samplers"][channel["sampler"]]
    times = skin.rows(sampler["input"], 1).ravel()
    weights = skin.rows(sampler["output"], 1).reshape(len(times), len(names)).copy()
    weights[:, column] = 0.
    if not len(weights) or np.any(weights != weights[0]):
        raise ValueError("Expected a fixed foundation for contact fitting")
    base = np.einsum("i,ijk->jk", weights[0], source)
    displacement = source[column].copy()
    active = np.linalg.norm(displacement, axis=1) > 1.e-7
    panels = [active & ~movable, active & movable]
    if not all(panel.any() for panel in panels) or np.any(
            panels[0][skin.triangles].any(1) & panels[1][skin.triangles].any(1)):
        raise ValueError("Expected two disjoint contact regions")
    envelopes = measure_contact(skin, clip, times, base, panels, trace, support, settings)
    targets = skin.primitive["targets"]
    source = np.concatenate((source, np.zeros_like(source[:1])))
    normal = fabric_normals(skin, base)
    names.append(settings["target"] + "-panel")
    targets.append({})
    for index, mask in ((column, ~movable), (-1, movable)):
        delta = displacement * mask[:, None]
        source[index] = delta
        targets[index].update(POSITION=add_values(skin.doc, raw, delta, "VEC3"),
                              NORMAL=add_values(skin.doc, raw, fabric_normals(skin, base+delta)-normal, "VEC3"))
    return source, clip, column, envelopes


def correction(skin, pose, movable, graph, policy=None, original=None):
    linear, posed, base = pose[:3]
    if policy is None:
        offset = np.zeros_like(posed)
        for _ in range(2):
            offset += .8 * predict(skin.position[:, :3], posed + offset, linear, movable, graph)
        fractions = (.45, .24, .12, .06)
    else:
        contact = np.einsum("ijk,ik->ij", linear, base) * movable[:, None]
        offset = transport_edges(skin.position[:, :3], posed, linear, movable, graph, contact,
                                 policy["edgeStiffness"], policy["contactRetention"],
                                 mobility=policy.get("mobility"))
        fractions = (.55, .28, .14, .07)
    for fraction in fractions:
        offset += relax(skin.position[:, :3], posed + offset, linear, skin.triangles, movable,
                        fraction=fraction, iterations=128)
    delta = np.zeros_like(posed)
    delta[movable] = np.linalg.solve(linear[movable], offset[movable, :, None])[:, :, 0]
    if not np.isfinite(delta).all() or np.linalg.norm(delta, axis=1).max() > .12:
        raise ValueError("Sleeve displacement outside contact envelope")
    if original is not None:
        return delta, posed_normal_delta(posed+offset, skin.triangles, linear, movable, original)
    return delta, fabric_normals(skin, base + delta) - fabric_normals(skin, base)


def fit(skin, clip, times, weights, source, movable, graph, policy=None, normals=None):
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
        original = None
        if normals is not None:
            original = normals[0] + np.einsum("i,ijk->jk", weights[i], normals[1])
        result = correction(skin, poses[i], movable, graph, policy, original)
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


def bake(skin, config=None, *, trace=None, support=None):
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
    influence = sleeve_influence(skin, settings["bones"])
    movable = influence > .001
    graph = neighborhood(skin.position[:, :3], settings["neighborhoodMeters"])
    raw = bytearray(skin.binary)
    if (trace is None) != (support is None):
        raise ValueError("Contact fitting requires both trace and support")
    policy = normals = None
    if trace is not None:
        policy = dict(settings["contact"], mobility=None)
        if "fullMobilityWeight" in policy:
            policy["mobility"] = panel_mobility(influence, policy["fullMobilityWeight"])
        if policy["clip"] not in selected:
            raise ValueError("Contact clip must be selected")
        source, contact_clip, column, envelopes = split_contact(
            skin, raw, source, movable, policy, trace, support)
        authored = skin.rows(skin.primitive["attributes"]["NORMAL"], 3)
        normal_targets = np.stack([
            accessor_rows(skin.doc, raw, t["NORMAL"], 3, "<f4") if "NORMAL" in t
            else np.zeros_like(authored) for t in targets])
        normals = authored, normal_targets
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
        if policy is not None:
            weights = np.column_stack((weights, np.zeros(len(times))))
            if clip == contact_clip:
                weights[:, [column, -1]] = envelopes
            elif weights[:, column].any():
                raise ValueError(f"Contact target also used by clip {clip}")
        curves[clip] = sampler["input"], times, weights, len(names), []
        if enabled:
            samples = fit(skin, clip, times, weights, source, movable, graph, policy, normals)
            if len(names) + len(samples) > TARGET_BUDGET:
                raise ValueError("Correction exceeds the mesh morph target budget")
            for row, (delta, normal_delta) in samples.items():
                curves[clip][-1].append(times[row])
                names.append(f"sleeve-area-{clip}-{row}")
                targets.append({"POSITION": add_values(skin.doc, raw, delta, "VEC3"),
                                "NORMAL": add_values(skin.doc, raw, normal_delta, "VEC3")})
    for clip, (accessor, times, original, first, keys) in curves.items():
        weights = np.zeros((len(times), len(names)))
        weights[:, :original.shape[1]] = original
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
    parser.add_argument("--pose-trace", type=Path)
    parser.add_argument("--support", type=Path)
    args = parser.parse_args()
    if args.output.exists() or args.output.is_symlink():
        parser.error("Choose a fresh output")
    jacket = Skin(*parse_glb(args.source))
    binary = bake(jacket, json.loads(args.config.read_bytes()), trace=args.pose_trace,
                  support=load_triangles(args.support) if args.support else None)
    write_glb(args.output, jacket.doc, binary)
