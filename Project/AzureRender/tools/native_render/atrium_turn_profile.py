"""Derive an upper-body turn layer from the user's in-place reference skeleton."""
import copy
import math

import numpy as np

from ..retarget_animation import qmatrix, quaternion, read_glb
from .atrium_cargo_probe import encode
from .atrium_expression_profile import PHASE
from .atrium_motion_profile import _curve, _sample, sha

MODEL = "c7f68749ee73332e6415993a7bf80b81c31205b7235a149f0b2fea36ebf96820"
SOURCE = "a_actor_lady_idle_turn_l_90"
UPPER = ["Bip001_Spine", "Bip001_Spine1", "Bip001_Spine2", "Bip001_Neck", "Bip001_Head"]
BASE = ["chr_0016_laevat_postmodel"] * 2 + ["Root", "Bip001", "Bip001_Pelvis"]


def chain(doc):
    current = doc["scenes"][doc.get("scene", 0)]["nodes"]
    result = []
    for name in BASE + UPPER:
        node, = [i for i in current if doc["nodes"][i]["name"] == name]
        if node in result or "matrix" in doc["nodes"][node]:
            raise ValueError("Expected a single articulated hierarchy")
        result.append(node)
        current = doc["nodes"][node].get("children", [])
    return result


def frames(doc, data, nodes):
    source = doc["animations"][6]
    if source["name"] != SOURCE or len(doc["animations"]) != 11 or len(doc["buffers"]) != 1:
        raise ValueError("Unexpected animation source")
    tracks = {}
    for row in source["channels"]:
        node = row["target"]["node"]
        if row["target"]["path"] != "rotation" or node not in nodes:
            continue
        sampler = source["samplers"][row["sampler"]]
        times = _curve(doc, data, sampler["input"]).ravel()
        values = _curve(doc, data, sampler["output"])
        if (sampler.get("interpolation", "LINEAR") != "LINEAR" or node in tracks
                or not np.isfinite(times).all() or np.any(np.diff(times) <= 0)
                or values.shape != (len(times), 4) or not np.isfinite(values).all()
                or np.max(np.abs(np.linalg.norm(values, axis=1)-1)) > 1.e-4):
            raise ValueError("Invalid upper body samples")
        tracks[node] = (times, values)
    if not all(node in tracks for node in nodes[len(BASE):]):
        raise ValueError("Incomplete turn sample")

    def rotation(k, t):
        if k not in tracks:
            return qmatrix(doc["nodes"][k].get("rotation", [0, 0, 0, 1]))
        return qmatrix(_sample(tracks[k], t, True))

    parent = np.eye(3)
    for node in nodes[:len(BASE)]:
        parent = parent @ rotation(node, 0)
    return parent, np.array([[rotation(k, i / 60.) for k in nodes[len(BASE):]] for i in range(31)])


def opposite(parent, rotations):
    # Mirror each *change of orientation* in model space. A bind-pose
    # translation, root rotation or left/right joint exchange would move a hip.
    mirror = np.diag([-1., 1., 1.])
    neutral = current = reflected = parent
    targets = []
    for origin, posed in zip(rotations[0], rotations[1], strict=True):
        neutral = neutral @ origin
        current = current @ posed
        target = mirror @ (current @ neutral.T) @ mirror @ neutral
        targets.append(reflected.T @ target)
        reflected = target
    return np.array(targets)


def controls(parent, samples):
    # Phase 0 and 1 s are neutral. This also protects the first frame before Lua runs.
    negative = np.array([opposite(parent, (samples[0], pose)) for pose in samples])
    both = np.concatenate((negative[:-1], negative[::-1], samples[1:]))
    tracks = []
    for node, origin in enumerate(samples[0]):
        values = np.array([quaternion(origin.T @ p[node]) for p in both])
        values[values[:, 3] < 0] *= -1
        if (not np.isfinite(values).all() or np.min(values[:, 3]) < math.cos(math.radians(22.5))
                or not np.allclose(values[[0, 60]], [0., 0., 0., 1.], atol=1.e-6)):
            raise ValueError("Turn envelope violated")
        values[[0, 60]] = [0., 0., 0., 1.]
        tracks.append(values.astype("<f4"))
    return np.stack(tracks)


def append(doc, data, nodes, tracks):
    result = copy.deepcopy(doc)
    output = bytearray(data)

    def track(values, kind, **fields):
        output.extend(b"\0" * (-len(output) % 4))
        result["bufferViews"].append(dict(buffer=0, byteOffset=len(output), byteLength=values.nbytes))
        result["accessors"].append(dict(componentType=5126, type=kind, count=len(values),
                                        bufferView=len(result["bufferViews"])-1, **fields))
        output.extend(values.tobytes())
        return len(result["accessors"])-1

    time = track(np.asarray(np.arange(91)/60, dtype="<f4"), "SCALAR", min=[0.], max=[1.5])
    anim = dict(name="Upper body turn response", channels=[], samplers=[])
    for node, values in zip(nodes[len(BASE):], tracks, strict=True):
        anim["channels"].append(dict(sampler=len(anim["samplers"]), target=dict(node=node, path="rotation")))
        anim["samplers"].append(dict(input=time, output=track(values, "VEC4"), interpolation="LINEAR"))
    result["animations"].append(anim)
    result["buffers"][0]["byteLength"] = len(output)
    return result, bytes(output)


def modify(graph, script):
    if (graph["schemaVersion"] != 5 or [x["id"] for x in graph["clipLayers"]] != ["focus"]
            or graph["clipLayers"][0]["clip"] != 10 or script.count(PHASE) != 1):
        raise ValueError("Unverified additive graph or script")
    result = copy.deepcopy(graph)
    paths = ["/".join(BASE+UPPER[:k+1]) for k in range(len(UPPER))]
    result["clipLayers"].append(dict(id="turn", clip=11, loop=False, weight=.5, bones=paths, rate=1.,
                                     timeParameter="turn", blendMode="additive", referenceSeconds=0.))
    prefix = PHASE.rsplit(" self:set(", 1)[0]
    prefix = prefix.replace(" self.focusTime = 0", """ self.focusTime = 0
 self.steer = 0
 self.heading = self:get("azure.transform", "rotation")[2]""")
    body = """ local heading = self:get("azure.transform", "rotation")[2]
 local delta = (heading - self.heading + 180) % 360 - 180
 self.heading = heading
 if dt > 0 and dt <= 0.1 and math.abs(delta) < 90 then
  local target = math.max(-1, math.min(1, delta / (dt * 540)))
  self.steer = self.steer + (target - self.steer) * (1 - math.exp(-dt / 0.080))
 else
  self.steer = 0
 end
 local turn = 1 + self.steer * 0.5
 self:set("azure.animator", "expression", string.format('{"clipLayerTimes":{"look":%.8f,"turn":%.8f}}', phase, turn))"""
    return result, script.replace(PHASE, prefix+body)


def derive(model, graph, script):
    if sha(model) != MODEL:
        raise ValueError("Unverified local character input")
    doc, chunks = read_glb(model)
    nodes = chain(doc)
    parent, poses = frames(doc, chunks[1][1], nodes)
    tracks = controls(parent, poses)
    result, data = append(doc, chunks[1][1], nodes, tracks)
    animator, response = modify(graph, script)
    return encode(result, data), animator, response


def _yaw(a, b):
    rotations = [np.array(j["world"]).reshape(4, 4).T[:3, :3] for j in (a, b)]
    change = rotations[1] @ np.linalg.inv(rotations[0])
    return math.degrees(math.atan2(change[0, 2]-change[2, 0], change[0, 0]+change[2, 2]))


def compare(reference, active, base_poses, turn_poses):
    """Compare lower-body transforms, the head lead and post-turn settling."""
    if len(reference) != 780 or len(active) != len(reference):
        raise ValueError("Expected two complete interactive routes")
    head, torso, yaw, steering = [], [], [], []
    metrics = [[], []]
    differences = set()
    for index, (before, after, original, derived) in enumerate(
            zip(reference, active, base_poses, turn_poses, strict=True)):
        if before.keys() != after.keys() or any(before[k] != after[k] for k in before if k != "animations"):
            raise ValueError("Interactive state outside animation changed")
        for a, b in zip(before["animations"], after["animations"], strict=True):
            if a["node"] != "hero":
                if a != b:
                    raise ValueError("Unrelated animation changed")
                continue
            if a.keys() != b.keys() or any(a[k] != b[k] for k in a if k != "springBones"):
                raise ValueError("Base motion, face or foot solver changed")
            for i, row in enumerate((a, b)):
                spring = row["springBones"]
                if (len(spring["joints"]) != 47 or len({j["chain"] for j in spring["joints"]}) != 15
                        or spring["steps"] != a["springBones"]["steps"]
                        or spring["reset"] != a["springBones"]["reset"]):
                    raise ValueError("Spring topology or integration changed")
                for j in spring["joints"]:
                    metrics[i].append([j["lengthError"], j["clearance"], j["displacement"]])
            ra = a["springBones"]["joints"]
            rb = b["springBones"]["joints"]
            for ja, jb in zip(ra, rb, strict=True):
                if (ja["joint"], ja["chain"]) != (jb["joint"], jb["chain"]):
                    raise ValueError("Spring chain order changed")
                if ja != jb:
                    differences.add(ja["chain"])
        if original["frame"] != index or derived["frame"] != index:
            raise ValueError("Unpaired skeletal trace")
        a, b = (row["nodes"]["hero"] for row in (original, derived))
        if a["model"] != b["model"] or a["morphs"] != b["morphs"]:
            raise ValueError("Character transform or morph weights changed")
        layers = b["animation"]["clipLayers"]
        if len(layers) != 2 or [v["id"] for v in layers] != ["focus", "turn"]:
            raise ValueError("Unexpected upper-body layers")
        layer = layers[-1]
        if layer["clip"] != 11 or layer["weight"] != .5 or not 0 <= layer["seconds"] <= 1.5:
            raise ValueError("Unexpected turn sample")
        if b["animation"] | {"clipLayers": layers[:-1]} != a["animation"]:
            raise ValueError("Existing clip phase changed")
        steering.append(layer["seconds"])
        ra, rb = ([j for j in row["joints"]] for row in (a, b))
        joints = [296, 295, 285, 282, 279, 278, 277, 274, 271, 270, 269, 224, 223, 132, 131]
        if ([j["index"] for j in ra[:15]] != joints or [j["index"] for j in rb[:15]] != joints
                or ra[:10] != rb[:10]):
            raise ValueError("Root, pelvis or feet moved relative to the control")
        head.append(_yaw(ra[14], rb[14]))
        torso.append(_yaw(ra[12], rb[12]))
        actor, = [item for item in after["characters"] if item["node"] == "hero"]
        yaw.append(actor["rotation"][1])
    h, t, steer = [np.array(v) for v in (head, torso, steering)]
    if not np.isfinite([h, t, steer, yaw]).all() or len(h) != 780:
        raise ValueError("Invalid paired trace")
    delta = (np.diff(yaw)+180) % 360-180
    stops = np.flatnonzero((abs(delta[1:]) < .05) & (abs(delta[:-1]) >= .05))+1
    settled = {}
    for lag in (6, 12, 21):
        valid = [s+lag for s in stops if s+lag < len(h) and np.all(abs(delta[s:s+lag]) < .05)]
        if len(valid) < 6:
            raise ValueError("Not enough uninterrupted stops")
        settled[str(lag)] = dict(count=len(valid), maxYaw=float(abs(h[valid]).max()))
    active = (abs(steer-1) > .1) & (steer > .49)
    same = int(np.sum(h[active]*(steer[active]-1) > 0))
    if (not -18 < h.min() < -8 or not 8 < h.max() < 18 or abs(t).max() >= 4
            or settled["21"]["maxYaw"] >= .25 or active.sum() < 20 or same != int(active.sum())):
        raise ValueError("Turn sign, amplitude or settling failed")
    springs = []
    for row in metrics:
        data = np.array(row)
        if data.shape != (780*47, 3) or not np.isfinite(data).all():
            raise ValueError("Incomplete spring evidence")
        springs.append(dict(lengthError=float(abs(data[:, 0]).max()), clearance=float(data[:, 1].min()),
                            displacement=float(data[:, 2].max())))
    return dict(frames=len(h), unchangedLowerJoints=10, activeSamples=same,
                headYaw=[float(h.min()), float(h.max())], upperSpineYaw=[float(t.min()), float(t.max())],
                recovery=settled, changedSprings=sorted(differences), springBounds=springs)


def main():
    import argparse
    import json
    from pathlib import Path
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("model", "graph", "controller", "output"):
        parser.add_argument(name, type=Path)
    options = parser.parse_args()
    data, graph, response = derive(options.model, json.loads(options.graph.read_bytes()),
                                   options.controller.read_text("utf-8"))
    options.output.mkdir(parents=True, exist_ok=False)
    (options.output/"model.glb").write_bytes(data)
    with (options.output/"animator.json").open("x", encoding="utf-8") as fp:
        json.dump(graph, fp, ensure_ascii=False, indent=2, allow_nan=False)
        fp.write("\n")
    (options.output/"review-focus.lua").write_bytes(response.encode("utf-8"))


if __name__ == "__main__":
    main()
