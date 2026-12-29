"""Verify Room contacts and prop motion from a complete Player pose trace."""

import argparse
from collections import Counter
import json
from pathlib import Path

import numpy as np

from tools.build_face_sdf import parse_glb
from tools.npr_room.room_seat_contact import Skin, crossing_mask
from tools.npr_room.room_seat_support import load_triangles
from tools.npr_room.room_seated_actions import CONFIG, read


CHAIR = "exchange-node-17948423897005421-326"
SASH = "exchange-node-17948423897004570-207"
CUP = "exchange-node-17948423897005445-329"
DESK_CUP = "exchange-node-17948423897005101-286"
PEN = "exchange-node-17948423897005052-279"
DESK_PEN = "exchange-node-17948423897005247-308"
PARTS = ("body", "face", "hair", "jacket", "bottom", "socks", "top")
CHECKS = CONFIG["checks"]
SYNC = {int(k): v for k, v in CHECKS["chairClips"].items()}
CLIPS = {key: set(values) for key, values in CHECKS["requiredClips"].items()}


def cells(mesh):
    """Enumerate intersected 4 cm grid cells. Key collisions only add candidates."""
    lower = np.floor(mesh.min(axis=1) / .04).astype(np.int64)
    upper = np.floor(mesh.max(axis=1) / .04).astype(np.int64)
    sizes = upper - lower + 1
    counts = sizes.prod(axis=1)
    faces = np.repeat(np.arange(len(mesh)), counts)
    local = np.arange(len(faces)) - np.repeat(counts.cumsum() - counts, counts)
    nx, ny, _ = sizes[faces].T
    coords = lower[faces] + np.column_stack((local % nx, local // nx % ny, local // (nx * ny)))
    return coords @ np.array([1, 256, 65536]), faces


class TriangleGrid:
    def __init__(self, mesh):
        self.mesh = mesh
        self.lower, self.upper = mesh.min(axis=1), mesh.max(axis=1)
        keys, faces = cells(mesh)
        order = np.argsort(keys)
        self.keys, self.faces = keys[order], faces[order]

    def crossings(self, mesh):
        keys, faces = cells(mesh)
        starts = np.searchsorted(self.keys, keys)
        counts = np.searchsorted(self.keys, keys, side="right") - starts
        i = np.repeat(faces, counts)
        j = self.faces[np.arange(len(i)) + np.repeat(starts - (counts.cumsum() - counts), counts)]
        overlap = ((mesh.min(axis=1)[i] <= self.upper[j]) & (mesh.max(axis=1)[i] >= self.lower[j])).all(axis=1)
        distinct = np.unique(i[overlap] * len(self.mesh) + j[overlap])
        i, j = np.divmod(distinct, len(self.mesh))
        first, second = mesh[i], self.mesh[j]
        return int(np.count_nonzero(crossing_mask(first, second) | crossing_mask(second, first)))


def matrix(values):
    return np.asarray(values).reshape(4, 4).T


def reconstruct(skin, node):
    world = np.tile(np.eye(4), (len(skin.doc["nodes"]), 1, 1))
    indices = {joint["index"] for joint in node["joints"]}
    required = {skin.joints[i] for i in np.unique(skin.slots[skin.weights > 0])}
    if not required <= indices:
        raise ValueError(f"Missing joint transforms {required - indices}")
    for joint in node["joints"]:
        world[joint["index"]] = matrix(joint["world"])
    values, = node["morphs"].values()
    delta = np.zeros_like(skin.position[:, :3])
    for name, target in zip(skin.mesh["extras"]["targetNames"], skin.primitive["targets"], strict=True):
        if values[name]:
            delta += values[name] * skin.rows(target["POSITION"], 3)
    return skin.vertices(world, delta)


def eye_axes(face):
    joints = {joint["index"]: matrix(joint["world"]) for joint in face["joints"]}
    head = np.linalg.inv(joints[8])
    return np.array([(head @ joints[i])[:3, 0] for i in (10, 12)])


def prop_timing(frames, first_clips, events, fps):
    """Compare mesh ownership with the matching source event, including release."""
    if not frames:
        raise ValueError("Missing prop trace")
    first, last = frames[0], frames[-1]
    if len(frames) != last - first + 1:
        raise ValueError("Unexpected prop handoff during motion")
    offsets = []
    for observed, (clip, name) in ((first, events["acquire"]), (last + 1, events["release"])):
        time = first_clips[clip] + events["times"][clip, name] * fps
        offsets.append(observed - time)
    # The renderer publishes a completed simulation tick on the following draw.
    if max(map(abs, offsets)) > 2:
        raise ValueError(f"Prop timing outside two presentation frames: {offsets}")
    return [first, last + 1]


def check_interruptions(actions, history, gaze_frames):
    case = CHECKS["interrupt"]
    busy = {a["key"] for a in actions if a.get("down") and a["frame"] > 0
            and history[a["frame"] - 1] in CLIPS["interrupt"]}
    look, = [a["frame"] for a in actions if a.get("down") and a["key"] == case["afterKey"]]
    if (not set(case["busyInputKeys"]) <= busy or set(history) - set(case["allowedClips"])
            or not gaze_frames or gaze_frames[0] != look or history[look] != 0):
        raise ValueError("Busy actor interrupted or failed to regain control")
    return sorted(busy)


def check_capture(room, folder, route):
    report = read(folder / "runtime.json")
    if report["scriptErrors"] or report["presentationErrors"]:
        raise ValueError("Player reported script or presentation errors")
    assets = room / "assets"
    chair = TriangleGrid(load_triangles(assets / "meshes/6b243847509b88c46a212517e0b30f36.glb"))
    skins = {key: Skin(*parse_glb(assets / "heroine" / f"{key}.glb")) for key in ("jacket", "bottom")}
    counts = Counter()
    errors, soles, sash, eyes, book, pen = [], [], [], [], [], []
    visible = {"cup": [], "pen": [], "book": []}
    history, gaze_frames, first_clips = [], [], {}
    hits = []
    fully_draped = 0
    with (folder / "pose-frames.jsonl").open(encoding="utf-8") as stream:
        for frame, line in enumerate(stream):
            trace = json.loads(line)
            nodes = trace["nodes"]
            actor = nodes["heroine-body"]["animation"]
            clip = actor["clip"]
            counts[clip] += 1
            history.append(clip)
            first_clips.setdefault(clip, frame)
            if nodes["heroine-face"]["animation"]["expressionActive"]:
                gaze_frames.append(frame)
            if frame != trace["frame"] or any(
                    nodes["heroine-" + part]["animation"]["clip"] != clip for part in PARTS):
                raise ValueError(f"Missing or unsynchronized character part at frame {frame}")
            seat = nodes[CHAIR]
            if clip in SYNC and (seat["animation"]["clip"] != SYNC[clip] or
                                 abs(seat["animation"]["seconds"] - actor["seconds"]) > .0001):
                raise ValueError(f"Chair phase mismatch at frame {frame}")
            transform = np.linalg.inv(matrix(seat["joints"][0]["world"]))
            meshes = {}
            for key, skin in skins.items():
                node = nodes["heroine-" + key]
                vertices = reconstruct(skin, node)
                errors.extend(np.linalg.norm(vertices[q["index"]] - q["world"]) for q in node["vertices"])
                local = vertices @ transform[:3, :3].T + transform[:3, 3]
                meshes[key] = local[skin.triangles]
                pairs = chair.crossings(meshes[key])
                if pairs:
                    hits.append((frame, key, pairs))
            weights, = nodes["heroine-jacket"]["morphs"].values()
            if sum(v for k, v in weights.items() if k.startswith("window-drape-")) > .999:
                fully_draped += 1
                pairs = TriangleGrid(meshes["bottom"]).crossings(meshes["jacket"])
                if pairs:
                    hits.append((frame, "jacket-bottom", pairs))
            samples = nodes["heroine-socks"]["vertices"]
            if len({q["index"] for q in samples}) != 32:
                raise ValueError("Expected 32 sole witnesses")
            soles.append(min(q["world"][1] for q in samples))
            if route == "window":
                sash.append(matrix(nodes[SASH]["model"])[2, 3])
            if route in {"props", "book", "pen"}:
                if (CUP in nodes) == (DESK_CUP in nodes) or (PEN in nodes) == (DESK_PEN in nodes):
                    raise ValueError(f"Ambiguous prop visibility at frame {frame}")
                if CUP in nodes:
                    visible["cup"].append(frame)
                if PEN in nodes:
                    visible["pen"].append(frame)
                    pen.append(nodes[PEN]["worldBounds"]["min"][1])
                book.append(next(x["seconds"] for x in actor["clipLayers"] if x["id"] == "HandheldBook"))
                if book[-1] > 0:
                    visible["book"].append(frame)
                eyes.append(eye_axes(nodes["heroine-face"]))
    command = read(folder / "cmd.json")
    if len(soles) != int(command[command.index("--capture-frames") + 1]):
        raise ValueError("Incomplete frame trace")
    if (CLIPS[route] - counts.keys() or not errors or not np.isfinite(errors).all()
            or not np.isfinite(soles).all() or max(errors) > 1e-5 or min(soles) < 0 or hits):
        raise ValueError(f"Failed contacts or coverage {counts}, hits {hits[:8]}, sole {min(soles)}")
    result = {"frames": len(soles), "clips": dict(counts), "crossings": len(hits),
              "minimumSoleMm": min(soles) * 1000, "reconstructionErrorMm": max(errors) * 1000}
    if route == "window":
        if not fully_draped or np.ptp(sash) < .30 or abs(sash[0] - sash[-1]) > .001:
            raise ValueError("Incomplete window cycle")
        result.update(sashTravelMm=float(np.ptp(sash) * 1000), drapedFrames=fully_draped)
    if route == "interrupt":
        result["blockedKeys"] = check_interruptions(read(folder / "actions.json")["actions"], history, gaze_frames)
    if route in {"props", "book", "pen"}:
        fps = int(command[command.index("--capture-fps") + 1])
        graph = read(assets / "heroine/native-layers-body-with-novel.json")
        times = {(track["clip"], event["name"]): event["seconds"]
                 for track in graph["eventTracks"] for event in track["events"]}
        for prop, binding in CHECKS["ownership"].items():
            if binding["acquire"][0] in CLIPS[route]:
                result[prop + "Interval"] = prop_timing(visible[prop], first_clips, dict(binding, times=times), fps)
    if route in {"props", "book"}:
        if max(book) < 3 or book[-1] > .001:
            raise ValueError("Incomplete cup or book motion")
        result.update(cupFrames=len(visible["cup"]), bookSeconds=max(book))
    if route in {"props", "pen"}:
        turn = np.asarray(eyes) - eyes[0]
        if (not pen or np.ptp(pen) < .7 or np.abs(turn[-1]).max() > 1e-4 or
                np.abs(turn[:, 0] - turn[:, 1]).max() < .0001 or
                np.linalg.norm(turn, axis=-1).max(axis=0).min() < .2):
            raise ValueError("Incomplete pen or independent eye motion")
        result.update(penFrames=len(pen), penTravelMm=float(np.ptp(pen) * 1000),
                      eyeAxisSeparation=float(np.abs(turn[:, 0] - turn[:, 1]).max()))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room", type=Path)
    parser.add_argument("capture", type=Path)
    parser.add_argument("route", choices=CLIPS)
    args = parser.parse_args()
    print(json.dumps(check_capture(args.room, args.capture, args.route), indent=2))
