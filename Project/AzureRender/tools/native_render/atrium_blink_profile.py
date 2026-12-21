"""Convert the local avatar's closed-lid controls to a separate additive layer."""
import copy
import hashlib
import math

import numpy as np

from ..retarget_animation import qmatrix, quaternion, read_glb
from .atrium_cargo_probe import encode
from .atrium_lighting_profile import read, require, digest
from .atrium_motion_profile import _curve
from .atrium_turn_profile import BASE, UPPER


PREFIX = "bbeeec180cc59a883a0d3071cc373aa31221e094d8958abf04328aa028ae694f"
REGISTRY = "5885e37fecd698bb71932018b1c32e9c57cbd5db64603e6c23814311295a7a30"
SOURCE = "39d6e0ebe092faed0e215f4f71d8a9a3235984f2ebbf4e44f9bb043952ee7cd5"
CONTROLLER = "23bd76a126c32e0c300f79495a0343eea62ae08ab878d1c1683d61eb06b98a25"
HEAD = BASE + UPPER + ["Face_Head"]


def xyz(vector):
    value = np.array([vector[k] for k in "xyz"], dtype=float)
    require(np.isfinite(value).all(), "Non-finite control")
    return value


def basis(degrees):
    # This avatar stores XYZ Euler channels, not Transform.eulerAngles.
    x, y, z = np.radians(degrees) / 2
    def axis(position, angle):
        q = np.zeros(4)
        q[position], q[3] = math.sin(angle), math.cos(angle)
        return qmatrix(q)
    return axis(2, z) @ axis(1, y) @ axis(0, x)


def paths(doc):
    result = {}
    pending = [(n, ()) for n in doc["scenes"][doc.get("scene", 0)]["nodes"]]
    visited = set()
    while pending:
        index, parent = pending.pop()
        require(0 <= index < len(doc["nodes"]) and index not in visited, "Invalid scene hierarchy")
        visited.add(index)
        node = doc["nodes"][index]
        path = parent + (node.get("name", ""),)
        if list(path[:len(HEAD)]) == HEAD:
            require(path not in result and "matrix" not in node, "Ambiguous local control")
            result[path] = index
        pending.extend((k, path) for k in node.get("children", []))
    return result


def controls(doc, source, registry):
    data = source["data"]
    names = data["allBoneNames"]
    poses = data["basePoseConfig"]
    lookup = {pose["boneID"]: (pose, name) for pose, name in zip(poses, names, strict=True)}
    records = {item["rid"]: item for item in registry}
    require(len(lookup) == len(set(names)) == len(names) == 95 and len(records) == len(registry) == 247
            and source["disableBlink"] == 0, "Unexpected avatar registry")
    available = paths(doc)
    result = {}
    errors = []
    for side, short in (("R", "Rt"), ("L", "Lf")):
        name = f"eye_thinkcloseeyes_a_{side}_ctrl"
        control, = [k for k, value in enumerate(data["morphMappingNames"]) if value == name]
        entry = records[data["morphMappingCfgs"][control]["rid"]]
        row = entry["data"]
        require(entry["class"] == "SkeletalMorphMappingData" and row["id"] == control
                and len(row["bones"]) == 20, "Wrong eye control")
        count = 0
        for bone in row["bones"]:
            origin, joint = lookup[bone["boneID"]]
            require(origin["boneNameHash"] == bone["boneNameHash"] and not np.any(xyz(bone["scale"])),
                    "Changed bone identifier or scale")
            # The optical roots have a different bind origin. Leave both with the gaze layer.
            if joint == f"eye{short}Joint":
                continue
            key, = [path for path in available if path[-1] == joint]
            index = available[key]
            node = doc["nodes"][index]
            initial = basis(xyz(origin["rotation"]))
            q = node.get("rotation", [0, 0, 0, 1])
            angle = math.degrees(math.acos(np.clip((np.trace(initial.T @ qmatrix(q))-1)/2, -1, 1)))
            mirrored = np.array([-1., 1., 1.])
            distance = np.linalg.norm(xyz(origin["position"])*mirrored-node.get("translation", [0, 0, 0]))
            require(distance < .000025 and angle < .005 and index not in result,
                    "Control origin does not match the model")
            errors.append([float(distance), angle])
            offset = xyz(bone["position"])*mirrored
            rotation = initial.T @ basis(xyz(origin["rotation"]) + xyz(bone["rotation"]))
            delta = quaternion(rotation)
            if delta[3] < 0:
                delta = -delta
            require(np.linalg.norm(offset) < .025 and delta[3] > .8, "Unexpected lid excursion")
            result[index] = ("/".join(key), offset, delta)
            count += 1
        require(count == 19, "Expected eyelids, lashes and lower eyebrow lines")
    return result, np.max(errors, axis=0).tolist()


def append(doc, binary, items):
    result = copy.deepcopy(doc)
    data = bytearray(binary)
    require(len(result["animations"]) == 12 and len(result["buffers"]) == 1, "Wrong animation chain")
    animation = dict(name="Local eyelid closure", channels=[], samplers=[])

    def track(values, kind, **fields):
        array = np.asarray(values, dtype="<f4")
        data.extend(bytes(-len(data) % 4))
        result["bufferViews"].append(dict(buffer=0, byteOffset=len(data), byteLength=array.nbytes))
        result["accessors"].append(dict(bufferView=len(result["bufferViews"])-1,
                                        type=kind, count=len(array), componentType=5126, **fields))
        data.extend(array.tobytes())
        return len(result["accessors"])-1

    time = track([0., 1.], "SCALAR", min=[0.], max=[1.])
    for node, (_, offset, rotation) in items.items():
        for attr, kind, neutral, end in (("translation", "VEC3", [0, 0, 0], offset),
                                          ("rotation", "VEC4", [0, 0, 0, 1], rotation)):
            if np.allclose(neutral, end, rtol=0, atol=1.e-9):
                continue
            sampler = len(animation["samplers"])
            animation["channels"].append(dict(sampler=sampler, target=dict(node=node, path=attr)))
            animation["samplers"].append(dict(input=time, interpolation="LINEAR", output=track([neutral, end], kind)))
    result["animations"].append(animation)
    result["buffers"][0]["byteLength"] = len(data)
    return result, bytes(data)


def modify(graph, script, items):
    require(graph["schemaVersion"] == 5 and [(row["id"], row["clip"]) for row in graph["clipLayers"]]
            == [("focus", 10), ("turn", 11)], "Expected gaze and steering")
    graph = copy.deepcopy(graph)
    graph["clipLayers"].append(dict(id="eyelids", clip=12, loop=False, rate=1., weight=1.,
                                     bones=[v[0] for v in items.values()], timeParameter="blink",
                                     blendMode="additive", referenceSeconds=0.))
    start = " self.focusTime = 0"
    control = """ self:set("azure.animator", "expression", string.format('{"clipLayerTimes":{"look":%.8f,"turn":%.8f}}', phase, turn))"""
    require(script.count(start) == script.count(control) == 1, "Unexpected steering script")
    body = """ self.blinkTime = (self.blinkTime + dt) % 12.9
 local blinkStart = self.blinkTime >= 10.1 and 10.1 or (self.blinkTime >= 5.3 and 5.3 or 1.7)
 local tBlink = (self.blinkTime - blinkStart) * 60
 local shutter = math.max(0, math.min(1, tBlink / 5, (13 - tBlink) / 7))
 shutter = shutter * shutter * (3 - 2 * shutter)
 self:set("azure.animator", "expression", string.format('{"clipLayerTimes":{"look":%.8f,"turn":%.8f,"blink":%.8f}}', phase, turn, shutter))"""
    return graph, script.replace(start, start+"\n self.blinkTime = 0").replace(control, body)


def derive(model, graph, script, root):
    require(digest(model) == SOURCE and hashlib.sha256(script.encode()).hexdigest() == CONTROLLER,
            "Unverified motion input")
    cfg, registry = root / "prefix.json", root / "managed_references.json"
    require(digest(cfg) == PREFIX and digest(registry) == REGISTRY, "Unknown local avatar")
    doc, chunks = read_glb(model)
    items, errors = controls(doc, read(cfg), read(registry))
    result, binary = append(doc, chunks[1][1], items)
    graph, controller = modify(graph, script, items)
    return encode(result, binary), graph, controller, dict(bones=len(items), maxError=errors,
                                                        channels=len(result["animations"][12]["channels"]))


def phase(frame):
    """Frame index is relative to the first rendered frame of each 60 Hz run."""
    time = frame % 774
    start = max((t for t in (102, 318, 606) if time >= t), default=102)
    tick = time - start
    value = max(0., min(1., tick / 5, (13 - tick) / 7))
    return value * value * (3 - 2 * value)


def sampled(rotation, times):
    neutral = np.array([0., 0., 0., 1.])
    theta = math.acos(np.clip(rotation[3], -1., 1.))
    if rotation[3] >= .999:
        q = (1 - times[:, None]) * neutral + times[:, None] * rotation
    else:
        q = np.sin(theta * (1 - times[:, None])) * neutral + np.sin(theta * times[:, None]) * rotation
    return q / np.linalg.norm(q, axis=1)[:, None]


def multiply(a, b):
    xyz = a[:3] * b[:, 3:] + a[3] * b[:, :3] + np.cross(a[:3], b[:, :3])
    w = a[3] * b[:, 3] - b[:, :3] @ a[:3]
    return np.column_stack([xyz, w])


def gaze_motion(doc, binary, items, rows):
    """Evaluate the existing additive gaze tracks on the same lid joints."""
    if "animations" not in doc:
        return {}
    layer = [row["nodes"]["hero"]["animation"]["clipLayers"][0] for row in rows]
    require(all(v["clip"] == 10 and abs(v["weight"] - .45) < 1.e-6 for v in layer), "Unexpected gaze")
    phase = np.array([v["seconds"] for v in layer])
    weight = np.array([v["weight"] for v in layer])[:, None]
    clip = doc["animations"][10]
    require(binary is not None and clip["channels"], "Missing gaze motion")
    start = min(_curve(doc, binary, clip["samplers"][c["sampler"]]["input"])[0, 0]
                for c in clip["channels"])
    result = {}
    for channel in clip["channels"]:
        index = channel["target"]["node"]
        if index not in items:
            continue
        sampler = clip["samplers"][channel["sampler"]]
        require(index not in result and channel["target"]["path"] == "translation"
                and sampler.get("interpolation", "LINEAR") == "LINEAR", "Invalid gaze track")
        keys = _curve(doc, binary, sampler["input"]).ravel()
        values = _curve(doc, binary, sampler["output"])
        require(len(keys) and keys[0] >= 0 and np.all(np.diff(keys) > 0) and values.shape == (len(keys), 3),
                "Unexpected gaze samples")
        delta = np.column_stack([np.interp(start + phase, keys, col) for col in values.T]) - values[0]
        result[index] = weight * delta
    return result


def verify_trace(doc, items, rows, clock, full=True, binary=None):
    """Verify the additive layer against local joint rotations and parent-relative positions."""
    require(len(rows) == len(clock) > 0, "Trace length mismatch")
    selected = None
    samples = []
    parents = {j: i for i, node in enumerate(doc["nodes"]) for j in node.get("children", [])}
    for i, (row, expected) in enumerate(zip(rows, clock, strict=True)):
        hero = row["nodes"]["hero"]
        layers = hero["animation"]["clipLayers"]
        require(row["frame"] == i and [layer["id"] for layer in layers] == ["focus", "turn", "eyelids"]
                and layers[2]["clip"] == 12 and layers[2]["weight"] == 1
                and abs(layers[2]["seconds"] - phase(expected)) < .0001, "Invalid eyelid envelope")
        joints = {value["index"]: value for value in hero["joints"]}
        if selected is None:
            selected = set(joints)
        require(selected == set(joints) and len(joints) == len(hero["joints"])
                and all(value["name"] == doc["nodes"][idx]["name"] for idx, value in joints.items()),
                "Joint selection changed")
        samples.append(joints)
    times = np.array([row["nodes"]["hero"]["animation"]["clipLayers"][2]["seconds"] for row in rows])
    tracked = set(items).intersection(selected)
    # A replay can end part way through a later blink. Require a full earlier recovery.
    require(tracked and (not full or set(items) == tracked)
            and times[0] == 0 and times.max() > .999 and np.any(times[np.argmax(times):] == 0),
            "Incomplete eyelid trace")
    worlds = {idx: np.asarray([s[idx]["world"] for s in samples]).reshape(-1, 4, 4).transpose(0, 2, 1)
              for idx in tracked | {parents[idx] for idx in tracked if parents[idx] in selected}}
    gaze = gaze_motion(doc, binary, tracked, rows)
    angles, errors = [], []
    for idx in sorted(tracked):
        node = doc["nodes"][idx]
        _, offset, delta = items[idx]
        q = np.array([s[idx]["localRotation"] for s in samples])
        target = multiply(np.asarray(node.get("rotation", [0, 0, 0, 1])), sampled(delta, times))
        for rotations in (q, target):
            length = np.linalg.norm(rotations, axis=1)
            require(np.max(abs(length - 1)) < .0001, "Invalid quaternion")
            rotations /= length[:, None]
        angles.append(np.max(np.degrees(2 * np.arccos(np.clip(abs((q * target).sum(axis=1)), 0, 1)))))
        parent = parents[idx]
        if parent in worlds:
            local = np.linalg.inv(worlds[parent]) @ worlds[idx]
            target = node.get("translation", [0, 0, 0]) + times[:, None] * offset
            if idx in gaze:
                target += gaze[idx]
            errors.append(np.max(np.linalg.norm(local[:, :3, 3] - target, axis=1)))
    require(errors and (not full or len(errors) == len(items)), "Missing eyelid parents")
    require(max(angles) < .01 and max(errors) < .00001, "Unexpected lid transform")
    overlap = max((np.max(np.linalg.norm(delta, axis=1)) for delta in gaze.values()), default=0.)
    return dict(rotations=len(angles), translations=len(errors), frames=len(rows),
                gazeJoints=len(gaze), peakGazeMm=float(1000 * overlap),
                peakDegrees=float(max(angles)), peakMm=float(max(errors) * 1000),
                closed=np.flatnonzero(times > .999).tolist(), active=int((times > .001).sum()))
