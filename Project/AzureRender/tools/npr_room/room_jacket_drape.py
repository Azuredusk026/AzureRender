"""Bake the Room jacket hem for reading and reaching the window."""

import argparse
from pathlib import Path
import re

import numpy as np

from tools.build_face_sdf import parse_glb, write_glb
from tools.npr_room.room_seat_contact import Skin, add_values, change_track, fabric_normals
from tools.retarget_animation import world_matrices


# Times in the source clips. Both actions begin with the same stand-up motion.
# Key poses bracket the reach and retraction, which differ in duration.
WINDOW_KEYS = {
    "anim_wild_window_0": (1.65, 2.1, 2.55, 3.15, 4.4, 6.55, 6.95, 7.35, 7.60),
    "anim_wild_window_close_0": (1.65, 2.1, 2.55, 3.15, 4.3, 5.8, 6.15, 6.55, 6.95),
}


def smooth(value):
    t = np.clip(value, 0, 1)
    return t * t * (3 - 2 * t)


def hem_weights(skin):
    indices = [i for i, node in enumerate(skin.doc["nodes"])
               if re.fullmatch(r"Character_Paka_[LR][FB]?[1-5]", node.get("name", ""))]
    selected = np.isin(np.asarray(skin.joints)[skin.slots], indices)
    weights = (selected * skin.weights).sum(axis=1)
    if not weights.any():
        raise ValueError("Jacket requires weighted front, side and back hem bones")
    return weights


def drape_pose(skin, world, spine, mask):
    # Project the shoulder axis onto the horizontal plane so the hem hangs
    # around the hips even when the spine rotates nearly parallel to the floor.
    lateral = world[spine][:3, 2].copy()
    lateral[1] = 0
    lateral /= np.linalg.norm(lateral)
    forward = np.cross([0., 1., 0.], lateral)
    x, height, z = skin.position[:, :3].T
    # Bind-space tailoring dimensions in metres. The opening in front of the
    # hips and the radial separation between shell and lining are preserved.
    drop = np.clip((1.23 - height) / .33, 0, 1.13)
    back, across = (z + .01) / .112, x / .16
    radius = np.hypot(back, across)
    stretch = np.maximum(1, .86 / np.maximum(radius, 1e-6))
    back, across = back * stretch, across * stretch
    depth = .225 * (1 - np.minimum(drop, 1)) ** 1.45 - .183 * back
    offset = .168 - .21 * drop + (.064 - .045 * drop) * back
    goal = world[skin.hips][:3, 3] + depth[:, None] * forward + (.193 * across)[:, None] * lateral
    goal[:, 1] += offset
    weight = smooth((drop - .03) / .59) * mask
    delta = (goal - skin.vertices(world)) * weight[:, None]
    # Ease the open placket forward where the raised thigh meets the waist.
    placket = smooth((-z - .02) / .06) * smooth((.155 - np.abs(x)) / .065)
    placket *= smooth((height - 1.04) / .10) * smooth((1.32 - height) / .11)
    delta += (.074 * placket)[:, None] * forward
    return np.linalg.solve(skin.vertex_maps(world)[:, :3, :3], delta[:, :, None])[:, :, 0]


def relax_reading_hem(skin, raw, mask):
    """Smooth the combined seated and reading corrections across split seams."""
    names = skin.mesh["extras"]["targetNames"]
    targets = skin.primitive["targets"]
    rest = targets[names.index("seat-contact-anim_story_base001_base")]
    reading = targets[names.index("anim_break_novel_base_start_0-contact")]
    base = skin.rows(rest["POSITION"], 3)
    total = base + skin.rows(reading["POSITION"], 3)
    selected = np.flatnonzero((mask > .5) & (skin.position[:, 1] < 1.22))
    points = skin.position[selected, :3]
    # A 45 mm neighbourhood spans both sides of a fold and the inner lining.
    distance2 = np.sum((points[:, None] - points) ** 2, axis=2)
    weights = np.exp(-.5 * distance2 / .045 ** 2)
    weights /= weights.sum(axis=1, keepdims=True)
    relaxed = total.copy()
    relaxed[selected] = weights @ total[selected]
    relaxed[selected, 1] += .012 * smooth(relaxed[selected, 1] / .05)
    normal = fabric_normals(skin, relaxed) - skin.rows(rest["NORMAL"], 3)
    reading.update(POSITION=add_values(skin.doc, raw, relaxed - base, "VEC3"),
                   NORMAL=add_values(skin.doc, raw, normal, "VEC3"))


READING_HOLDS = {"anim_break_novel_base_loop", "anim_break_novel_sub_action_end"}


def fill_reading_hold(name, names, weights):
    if name in READING_HOLDS:
        weights[:, names.index("anim_break_novel_base_start_0-contact")] = 1.


def hold_reading_contact(skin, raw):
    """Keep the reading correction during native page-turn exits, including one-frame loops."""
    names = skin.mesh["extras"]["targetNames"]
    for clip, animation in enumerate(skin.doc["animations"]):
        if animation["name"] not in READING_HOLDS:
            continue
        channel, = [c for c in animation["channels"] if c["target"]["path"] == "weights"]
        sampler = animation["samplers"][channel["sampler"]]
        weights = skin.rows(sampler["output"], 1).reshape(-1, len(names)).copy()
        fill_reading_hold(animation["name"], names, weights)
        change_track(skin.doc, raw, clip, skin.mesh_node, "weights", sampler["input"],
                     weights.ravel(), "SCALAR")
    skin.doc["buffers"][0]["byteLength"] = len(raw)


def bake(skin):
    names = skin.mesh["extras"]["targetNames"]
    if any(name.startswith("window-drape-") for name in names):
        raise ValueError("Use a jacket before the window drape bake")
    active = {row["name"]: i for i, row in enumerate(skin.doc["animations"])}
    spine, = [i for i, node in enumerate(skin.doc["nodes"]) if node.get("name") == "Character_Spine2"]
    mask = hem_weights(skin)
    count = len(names)
    raw = bytearray(skin.binary)
    relax_reading_hem(skin, raw, mask)
    curves = {}
    for name, keys in WINDOW_KEYS.items():
        clip = active[name]
        curves[clip] = len(names), keys
        tracks = list(skin.tracks(clip))
        for t in keys:
            world = world_matrices(skin.local_pose(tracks, t), skin.parents)
            delta = drape_pose(skin, world, spine, mask)
            skin.primitive["targets"].append({
                "POSITION": add_values(skin.doc, raw, delta, "VEC3"),
                "NORMAL": add_values(skin.doc, raw, fabric_normals(skin, delta), "VEC3"),
            })
            names.append(f"window-drape-{clip}-{t:.2f}")
    skin.mesh["weights"].extend([0.] * (len(names) - count))
    for clip, animation in enumerate(skin.doc["animations"]):
        channel = next((c for c in animation["channels"] if c["target"]["path"] == "weights"), None)
        if not channel:
            if clip in curves:
                raise ValueError("Window motion requires baked seat weights")
            continue
        sampler = animation["samplers"][channel["sampler"]]
        if sampler.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError("Expected linear jacket morph weights")
        times = skin.rows(sampler["input"], 1).ravel()
        weights = np.zeros((len(times), len(names)))
        weights[:, :count] = skin.rows(sampler["output"], 1).reshape(-1, count)
        fill_reading_hold(animation["name"], names, weights)
        if clip in curves:
            first, keys = curves[clip]
            if times[0] > keys[0] or times[-1] < keys[-1] or np.diff(times).max() > .017:
                raise ValueError("Window drape requires full 60 Hz contact sampling")
            influence = smooth((times - 1.41) / .68) * smooth((keys[-1] + .12 - times) / .57)
            for index, basis in enumerate(np.eye(len(keys))):
                weights[:, first + index] = np.interp(times, keys, basis) * influence
        change_track(skin.doc, raw, clip, skin.mesh_node, "weights", sampler["input"],
                     weights.ravel(), "SCALAR")
    skin.doc["buffers"][0]["byteLength"] = len(raw)
    return raw


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("jacket", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--bottom", action="store_true", help="Apply only the reading loop to the trousers")
    options = parser.parse_args()
    if options.output.exists():
        parser.error("Choose a new output to preserve the source mesh")
    garment = Skin(*parse_glb(options.jacket))
    if options.bottom:
        binary = bytearray(garment.binary)
        hold_reading_contact(garment, binary)
    else:
        binary = bake(garment)
    write_glb(options.output, garment.doc, binary)
