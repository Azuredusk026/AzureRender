"""Refine sampled area morphs using a two-link fold constraint."""

import argparse
import json
from pathlib import Path

import numpy as np

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.garment_fold import align_normals, separate, unit
from tools.npr_room.garment_orientation import posed_normal_delta
from tools.npr_room.room_seat_contact import Skin, add_values
from tools.npr_room.room_sleeve import sleeve_influence
from tools.retarget_animation import world_matrices


def fit_joint(skin, settings):
    if settings["schemaVersion"] != 1:
        raise ValueError("Unsupported joint recipe")
    bones = settings["bones"]
    if len(bones) != 2:
        raise ValueError("Expected parent and child bone")
    sleeve_influence(skin, bones)
    slots = [next(k for k, i in enumerate(skin.joints) if skin.doc["nodes"][i]["name"] == name)
             for name in bones]
    parent, child = [skin.joints[i] for i in slots]
    if skin.parents[child] != parent:
        raise ValueError("Expected consecutive joints")
    rest = skin.position[:, :3]
    a, b = np.linalg.inv(skin.bind[slots])[:, :3, 3]
    along = (rest-b) @ unit(b-a)
    influence = np.stack([(skin.weights*(skin.slots == k)).sum(1) for k in slots], 1)
    influence = np.clip(influence.sum(1).astype(float), 0., 1.)
    faces = skin.triangles
    shapes = skin.primitive["targets"]
    names = skin.mesh["extras"]["targetNames"]
    index, = [i for i, clip in enumerate(skin.doc["animations"]) if clip["name"] == settings["clip"]]
    columns = [i for i, name in enumerate(names) if name.startswith(f"sleeve-area-{index}-")]
    if not columns or len(names) != len(shapes) or any(skin.mesh["weights"][j] for j in columns):
        raise ValueError("Expected inactive sampled sleeve shapes")
    for k, clip in enumerate(skin.doc["animations"]):
        for ch in clip["channels"]:
            if ch["target"]["path"] != "weights":
                continue
            track = clip["samplers"][ch["sampler"]]
            if ch["target"]["node"] != skin.mesh_node or track.get("interpolation","LINEAR") != "LINEAR":
                raise ValueError("Expected one mesh with linear weight tracks")
            data = skin.rows(track["output"], 1).reshape(-1, len(names))
            if k != index and data[:, columns].any():
                raise ValueError("Fold sample shared with another clip")
    clip = skin.doc["animations"][index]
    channel, = [ch for ch in clip["channels"] if ch["target"]["path"] == "weights"]
    track = clip["samplers"][channel["sampler"]]
    times = skin.rows(track["input"], 1).ravel()
    rate = settings["sampleRate"]
    weights = skin.rows(track["output"], 1).reshape(len(times), len(names))
    if (not np.isfinite(rate) or rate <= 0 or not np.isfinite(weights).all()
            or not np.allclose(times, np.arange(len(times))/rate, atol=1.e-6, rtol=0.)):
        raise ValueError("Expected a uniform sample grid starting at zero")
    attrs = skin.primitive["attributes"]
    normal = skin.rows(attrs["NORMAL"], 3)
    normal_shapes = np.stack([skin.rows(t["NORMAL"], 3) if "NORMAL" in t
                              else np.zeros_like(rest) for t in shapes])
    positions = [skin.rows(t["POSITION"], 3) for t in shapes]
    tracks = list(skin.tracks(index))
    raw = bytearray(skin.binary)
    for j in columns:
        row, = np.flatnonzero(weights[:, j] == 1.)
        sample = weights[row]
        if np.count_nonzero(sample[columns]) != 1:
            raise ValueError("Expected isolated fold key")
        world = world_matrices(skin.local_pose(tracks, row/rate), skin.parents)
        maps = skin.vertex_maps(world)
        linear = maps[:, :3, :3]
        pivot = world[child][:3, 3]
        parent_axis = unit(world[parent][:3, 3]-pivot)
        tip = unit(world[child][:3, :3] @ skin.bind[slots[1], :3, :3] @ (b-a))
        delta = sum(weight*pos for weight, pos in zip(sample, positions) if weight)
        posed = np.einsum("ijk,ik->ij", linear, rest+delta) + maps[:, :3, 3]
        inc = separate(rest, posed, linear, faces, along, influence, pivot,
                       parent_axis, tip, **settings["fold"])
        if not inc.any():
            continue
        moved = np.linalg.norm(inc, axis=1) > 1.e-9
        change = np.linalg.solve(linear, inc[:, :, None])[:, :, 0]
        affected = np.zeros(len(rest), bool)
        affected[faces[moved[faces].any(1)]] = True
        base = normal + np.einsum("i,ijk->jk", sample, normal_shapes)
        dn = posed_normal_delta(posed+inc, faces, linear, affected, base)
        dn += align_normals(posed+inc, faces, linear, base+dn, affected)
        shapes[j].update(POSITION=add_values(skin.doc, raw, positions[j]+change, "VEC3"),
                         NORMAL=add_values(skin.doc, raw, normal_shapes[j]+dn, "VEC3"))
    skin.doc["buffers"][0]["byteLength"] = len(raw)
    return raw


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("target", type=Path)
    parser.add_argument("--config", type=Path, default=Path(__file__).with_name("room-fold.json"))
    args = parser.parse_args()
    if args.target.exists() or args.target.is_symlink():
        parser.error("Choose a fresh output")
    mesh = Skin(*parse_glb(args.source))
    binary = fit_joint(mesh, json.loads(args.config.read_bytes()))
    write_glb(args.target, mesh.doc, binary)
