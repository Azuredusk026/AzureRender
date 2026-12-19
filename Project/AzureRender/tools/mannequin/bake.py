"""Pack a locally exported UE5 Manny and its animation sequences for AzureRender."""
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys

import numpy as np

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from humanoid_contract import bind_humanoid, parents_from_children
from humanoid_showcase.geometry import Model, Source, unit

MESH = "SKM_Manny_Simple"
CLIPS = ("MM_Idle", "MF_Unarmed_Walk_Fwd", "MF_Unarmed_Jog_Fwd",
         "MM_Jump", "MM_Fall_Loop", "MM_Land")


def write_json(path, obj):
    path.write_bytes((json.dumps(obj, ensure_ascii=False, indent=2) + "\n").encode())


def contract(nodes):
    parents = parents_from_children(nodes)

    def path(i):
        name = nodes[i]["name"]
        return name if parents[i] == -1 else path(parents[i]) + "/" + name

    paths = {node["name"]: path(i) for i, node in enumerate(nodes)}
    bones = {"hips": paths["pelvis"], "spine": paths["spine_01"], "head": paths["head"]}
    for side, suffix in (("left", "_l"), ("right", "_r")):
        for semantic, joint in (("UpperArm", "upperarm"), ("LowerArm", "lowerarm"),
                                ("Hand", "hand"), ("UpperLeg", "thigh"),
                                ("LowerLeg", "calf"), ("Foot", "foot")):
            bones[side + semantic] = paths[joint + suffix]
    result = dict(schemaVersion=1, bones=bones)
    bind_humanoid(nodes, parents, result)
    return result


def texture(directory, ffmpeg, prefix, kind):
    args = [ffmpeg, "-v", "error", "-i", str(directory / f"{prefix}_{kind}.tga")]
    if kind == "MRA":
        # UE stores metal, roughness, occlusion. glTF expects occlusion, roughness, metal.
        args.extend(["-vf", "colorchannelmixer=rr=0:rb=1:bb=0:br=1"])
    args.extend(["-frames:v", "1", "-pix_fmt", "rgb24", "-f", "image2pipe", "-c:v", "png", "-"])
    return subprocess.check_output(args)


def add_mesh(source, model, directory, ffmpeg):
    g, doc = source.g, model.g
    mesh, = g["meshes"]
    if mesh["name"] != MESH or len(mesh["primitives"]) != 2:
        raise ValueError("Expected the two material slots of SKM_Manny_Simple")
    doc["asset"] = dict(version="2.0", generator="AzureRender UE mannequin importer",
                        copyright="Manny and animations © Epic Games, Inc.")
    doc["nodes"] = deepcopy(g["nodes"])
    if doc["nodes"][0] != dict(skin=0, mesh=0, children=[1]):
        raise ValueError("Unexpected UE skinned root")
    doc["nodes"][0] = dict(name="Manny", skin=0, mesh=0)
    doc["scenes"][0]["nodes"] = [0, 1]
    bind = source.inverse_bind()
    joints = g["skins"][0]["joints"]
    doc["skins"] = [dict(name="Manny", joints=joints, skeleton=1,
                         inverseBindMatrices=model.array(bind.transpose(0, 2, 1).reshape(-1, 16)))]
    for slot, part in enumerate(mesh["primitives"]):
        if part["material"] != slot:
            raise ValueError("Unexpected material order")
        key = f"T_Manny_{slot+1:02d}"
        color = model.texture(key + "_D", texture(directory, ffmpeg, key, "D"))
        orm = model.texture(key + "_ORM", texture(directory, ffmpeg, key, "MRA"))
        pbr = dict(baseColorTexture=color, metallicRoughnessTexture=orm, metallicFactor=.5,
                   roughnessFactor=1.0)
        doc["materials"].append(dict(name=key, pbrMetallicRoughness=pbr, occlusionTexture=orm))
        attrs = {k: source.array(v) for k, v in part["attributes"].items()}
        # The runtime accepts four influences. Keep the four largest per vertex.
        weights = np.hstack([attrs.pop("WEIGHTS_0"), attrs.pop("WEIGHTS_1")])
        indices = np.hstack([attrs.pop("JOINTS_0"), attrs.pop("JOINTS_1")])
        keep = np.argsort(-weights, axis=1, kind="stable")[:, :4]
        weights = np.take_along_axis(weights, keep, axis=1)
        indices = np.take_along_axis(indices, keep, axis=1)
        if np.any(weights.sum(1) <= 0) or np.any(indices >= len(joints)):
            raise ValueError("Invalid skin influences")
        attrs["JOINTS_0"] = indices
        attrs["WEIGHTS_0"] = weights / weights.sum(1, keepdims=True)
        attrs["NORMAL"] = unit(attrs["NORMAL"])
        tangent = attrs["TANGENT"]
        attrs["TANGENT"] = np.column_stack((unit(tangent[:, :3]), np.sign(tangent[:, 3])))
        model.mesh("Manny", attrs, source.array(part["indices"]), slot)
    doc["meshes"][0]["primitives"].extend(doc["meshes"].pop()["primitives"])
    return {doc["nodes"][node]["name"]: m for node, m in zip(joints, bind)}


def cycle(values, repeats, offset, rotation):
    # These in-place sequences contain two walks or three jogs. Average corresponding
    # samples across cycles so that contact is on the same foot at phase zero.
    t = np.linspace(0, 1, 31)
    phase = (t + offset) % 1.0
    phase[-1] = phase[0]
    x = (phase[:, None] + np.arange(repeats)) * (len(values) - 1) / repeats
    keys = np.stack([np.interp(x, np.arange(len(values)), v) for v in values.T], axis=2)
    if rotation:
        keys = np.where((keys * keys[:, :1]).sum(2, keepdims=True) < 0, -keys, keys)
    return t, keys.mean(1)


def tracks(slot, times, values, rest, rotation):
    values = values.astype(float)
    if rotation:
        signs = np.where((values[1:] * values[:-1]).sum(1) < 0, -1, 1)
        values[1:] *= np.cumprod(signs)[:, None]
    if slot in (1, 2, 6, 7):
        t, values = cycle(values, 3 if slot == 2 else 2, .925 if slot == 2 else .75, rotation)
        times = t * (.65 if slot == 2 else .96)
        if slot in (6, 7):
            if rotation:
                values[values @ rest < 0] *= -1
            a = np.clip(np.minimum(t, 1-t)*6, 0, 1)
            values = rest + (values-rest)*(a*a*(3-2*a))[:, None]
            times = t * 1.67
    elif slot == 3:
        times = times * (.35 / times[-1])
    elif slot == 5:
        times = times * (.40 / times[-1])
    return times, unit(values) if rotation else values


def add_animations(directory, source, model, *, idle_only=False):
    names = [n.get("name") for n in source.g["nodes"]]
    rest, durations = {}, []
    model.g["animations"] = []
    for slot, name in enumerate((*CLIPS, CLIPS[1], CLIPS[1])):
        if idle_only and slot > 0:
            break
        data = Source((directory / (name + ".glb")).read_bytes())
        g = data.g
        if (g["meshes"][0]["name"] != MESH or names != [n.get("name") for n in g["nodes"]]
                or parents_from_children(g["nodes"]) != parents_from_children(source.g["nodes"])):
            raise ValueError(f"Preview skeleton mismatch for {name}")
        clip, = g["animations"]
        label = name if slot < 6 else ("TurnLeft" if slot == 6 else "TurnRight")
        target = dict(name=label, channels=[], samplers=[])
        time_arrays = {}
        for channel in clip["channels"]:
            key = channel["target"]["node"], channel["target"]["path"]
            sampler = clip["samplers"][channel["sampler"]]
            if sampler.get("interpolation", "LINEAR") != "LINEAR":
                raise ValueError("Expected baked linear keys")
            times = data.array(sampler["input"])[:, 0]
            values = data.array(sampler["output"])
            if slot == 0:
                rest[key] = values[0].copy()
            times, values = tracks(slot, times, values, rest[key], key[1] == "rotation")
            encoded = times.astype("<f4").tobytes()
            if encoded not in time_arrays:
                time_arrays[encoded] = model.array(times, bounds=True)
            target["channels"].append(dict(target=channel["target"], sampler=len(target["samplers"])))
            target["samplers"].append(dict(input=time_arrays[encoded], output=model.array(values)))
        durations.append(float(times[-1]))
        model.g["animations"].append(target)
    return durations


def motion(bind, durations):
    graph = json.loads((ROOT / "projects/Core3CShowcase/assets/manny.json").read_bytes())
    for state in graph["states"]:
        for sample in state.get("blendSpace", {}).get("samples", []):
            sample["duration"] = durations[sample["clip"]]
    feet = graph["footPlant"]
    for side, leg in zip(("l", "r"), feet["legs"]):
        m = bind["foot_" + side]
        x = np.linalg.inv(m)[0, 3]
        leg.update(sole=(m @ [x, 0, .132, 1])[:3].tolist(),
                   heel=(m @ [x, 0, -.060, 1])[:3].tolist())
    return graph


def bake(directory, destination, ffmpeg):
    destination.mkdir(parents=True, exist_ok=True)
    model = Model()
    source = Source((directory / (MESH + ".glb")).read_bytes())
    bind = add_mesh(source, model, directory, ffmpeg)
    guide = deepcopy(model)
    durations = add_animations(directory, source, model)
    write_json(destination / "manny.humanoid.json", contract(model.g["nodes"]))
    write_json(destination / "manny.json", motion(bind, durations))
    model.save(destination / "manny.glb")
    for material in guide.g["materials"]:
        material["pbrMetallicRoughness"]["baseColorFactor"] = [.115, .41, .86, 1]
    add_animations(directory, source, guide, idle_only=True)
    guide.save(destination / "manny-guide.glb")
