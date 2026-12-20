"""Derive a local additive eye track without replacing locomotion or the safety script."""

import argparse
import copy
import json
from pathlib import Path

import numpy as np

from ..retarget_animation import read_glb
from .atrium_cargo_probe import encode
from .atrium_motion_profile import SOURCE_GRAPH, SOURCE_MODEL, _curve, _save, configure, sha


SAFETY = "9298a63e63b32533ed65f5d08966d20d8e72b1066a24e1ed2398c35504efa7a3"
JOINTS = {
    48: "eyeRtJoint", 64: "eyeRt06Joint", 65: "eyeRt07Joint", 66: "eyeRt08Joint",
    67: "eyeLfJoint", 83: "eyeLf06Joint", 84: "eyeLf07Joint", 85: "eyeLf08Joint",
    86: "browRt01Joint", 87: "browRt02Joint", 91: "browLf01Joint", 92: "browLf02Joint",
}
SOURCE_CLIP = "a_actor_laevat_walk_loop_entry"
PHASE = """function init()
 self.focusTime = 0
end
function update(dt)
 self.focusTime = (self.focusTime + dt) % 4.0
 local t = math.min(3.2, self.focusTime)
 local phase = (1 - math.cos(t * math.pi / 1.6)) * (32/60)
 self:set("azure.animator", "expression", string.format('{"clipLayerTimes":{"look":%.8f}}', phase))"""


def ordered_paths(doc):
    nodes = doc["nodes"]
    joints = doc["skins"][0]["joints"]
    parents = {}
    for i, node in enumerate(nodes):
        for child in node.get("children", ()):
            if child in parents:
                raise ValueError("Ambiguous parent")
            parents[child] = i
    result = []
    for joint, name in JOINTS.items():
        index = joints[joint]
        path = []
        seen = set()
        while index is not None:
            if index in seen:
                raise ValueError("Cyclic face hierarchy")
            seen.add(index)
            part = nodes[index]["name"]
            if not part or "/" in part:
                raise ValueError("Invalid node name")
            path.insert(0, part)
            index = parents.get(index)
        if path[-2:] != ["Face_Head", name]:
            raise ValueError("Unexpected facial joint")
        result.append("/".join(path))
    return result


def inspect_tracks(doc, binary):
    clip = doc["animations"][1]
    if clip["name"] != SOURCE_CLIP:
        raise ValueError("Unexpected face reference clip")
    selected = {doc["skins"][0]["joints"][j]: j for j in JOINTS}
    changes = {}
    for channel in clip["channels"]:
        target = channel["target"]
        if target["node"] not in selected:
            continue
        joint = selected[target["node"]]
        sampler = clip["samplers"][channel["sampler"]]
        times = _curve(doc, binary, sampler["input"]).ravel()
        samples = _curve(doc, binary, sampler["output"])
        constant_scale = target["path"] == "scale" and np.allclose(samples, samples[0])
        mode = sampler.get("interpolation", "LINEAR")
        if ((mode != "LINEAR" and not (mode == "STEP" and constant_scale)) or len(times) != len(samples)
                or not np.isfinite(times).all() or not np.isfinite(samples).all() or np.any(np.diff(times) <= 0)):
            raise ValueError("Invalid facial track")
        if target["path"] == "rotation":
            lengths = np.linalg.norm(samples, axis=1)
            if np.any(np.abs(lengths - 1.) > .001):
                raise ValueError("Non-unit facial rotation")
            q = samples / lengths[:, None]
            maximum = float(np.rad2deg(2 * np.arccos(np.clip(np.abs(q @ q[0]), 0., 1.))).max())
            unit, limit = "degrees", 10.
        elif target["path"] == "translation":
            maximum = float(1000 * np.linalg.norm(samples - samples[0], axis=1).max())
            unit, limit = "mm", 1.5
        elif constant_scale:
            continue
        else:
            raise ValueError("Unexpected facial scale or morph")
        if maximum < .001:
            continue
        expected = "degrees" if joint in (48, 67) else "mm"
        if (unit != expected or maximum > limit or joint in changes or len(times) != 65
                or not np.allclose(times, np.arange(1, 66) / 60., atol=1.e-6)):
            raise ValueError("A facial track exceeds the reference envelope")
        changes[joint] = dict(name=JOINTS[joint], unit=unit, maximum=maximum)
    if set(changes) != set(JOINTS):
        raise ValueError("Missing eye movement")
    return changes


def layer(graph, paths):
    if (graph.get("schemaVersion") != 2 or "clipLayers" in graph or len(paths) != len(JOINTS)
            or [path.split("/")[-2:] for path in paths] != [["Face_Head", name] for name in JOINTS.values()]):
        raise ValueError("Incompatible eye layer")
    result = copy.deepcopy(graph)
    result["schemaVersion"] = 5
    result["clipLayers"] = [dict(id="focus", clip=1, loop=False, rate=1., weight=.45, bones=list(paths),
                                 timeParameter="look", blendMode="additive", referenceSeconds=0.)]
    return result


def inject(safety):
    if safety.count("function update(dt)") != 1 or "function init(" in safety:
        raise ValueError("Unexpected safety script")
    return safety.replace("function update(dt)", PHASE)


def bind(scene):
    data = copy.deepcopy(scene)
    hero, = [n for n in data["nodes"] if n["id"] == "hero"]
    script = hero["components"]["azure.script"]["data"]
    if (script["asset"] != "assets:/atrium-safety.lua" or
            hero["components"]["azure.animator"]["data"]["asset"] != "assets:/joint-playable-speed-blend.json"):
        raise ValueError("Unexpected animator or script")
    script["asset"] = "assets:/review-focus.lua"
    return data


def smooth_curve(samples, rotation):
    """Symmetric 100 ms support on either side, with mirrored endpoints."""
    values = np.array(samples, dtype=float, copy=True)
    if (values.ndim != 2 or values.shape[1] != (4 if rotation else 3)
            or len(values) < 7 or not np.isfinite(values).all()):
        raise ValueError("Invalid facial samples")
    if rotation:
        lengths = np.linalg.norm(values, axis=1)
        if np.max(np.abs(lengths - 1.)) > .001:
            raise ValueError("Invalid facial rotation")
        values /= lengths[:, None]
        dots = values @ values[0]
        if np.min(np.abs(dots)) < np.cos(np.deg2rad(5.01)):
            raise ValueError("Facial rotations exceed the small-angle envelope")
        values[dots < 0.] *= -1.
    kernel = np.exp(-.5 * (np.arange(-6, 7, dtype=float) / 2.)**2)
    kernel /= kernel.sum()
    extended = np.pad(values, ((6, 6), (0, 0)), mode="reflect")
    filtered = np.stack([np.convolve(track, kernel, "valid") for track in extended.T], axis=1)
    if rotation:
        filtered /= np.linalg.norm(filtered, axis=1)[:, None]
    return filtered.astype("<f4")


def append_filtered_layer(doc, binary):
    """Keep source accessors, skeleton, base clips and rig metadata untouched."""
    inspect_tracks(doc, binary)
    result = copy.deepcopy(doc)
    output = bytearray(binary)
    source = doc["animations"][1]
    selected = {doc["skins"][0]["joints"][j]: j for j in JOINTS}
    clip = dict(name="focus-smoothed", channels=[], samplers=[])
    used = set()
    for channel in source["channels"]:
        target = channel["target"]
        joint = selected.get(target["node"])
        path = target["path"]
        if joint is None or path != ("rotation" if joint in (48, 67) else "translation"):
            continue
        if joint in used:
            raise ValueError("Ambiguous eye channel")
        used.add(joint)
        sampler = source["samplers"][channel["sampler"]]
        samples = _curve(doc, binary, sampler["output"])
        data = smooth_curve(samples, path == "rotation")
        output.extend(b"\0" * (-len(output) % 4))
        result["bufferViews"].append(dict(buffer=0, byteOffset=len(output), byteLength=data.nbytes))
        result["accessors"].append(dict(componentType=5126, type="VEC4" if path == "rotation" else "VEC3",
                                        bufferView=len(result["bufferViews"])-1, count=len(data)))
        output.extend(data.tobytes())
        clip["channels"].append(dict(sampler=len(clip["samplers"]), target=copy.deepcopy(target)))
        clip["samplers"].append(dict(input=sampler["input"], output=len(result["accessors"])-1,
                                     interpolation="LINEAR"))
    if used != set(JOINTS) or len(result["buffers"]) != 1:
        raise ValueError("Incomplete facial layer")
    result["animations"].append(clip)
    result["buffers"][0]["byteLength"] = len(output)
    return result, bytes(output)


def prepare(root, level, output, smooth=False):
    graph = root / "content-assets/joint-playable-speed-blend.json"
    model = root / "content-character/hero-idle-opaque-overlays.glb"
    safety = root / "content-assets/atrium-safety.lua"
    if (sha(graph), sha(model), sha(safety)) != (SOURCE_GRAPH, SOURCE_MODEL, SAFETY):
        raise ValueError("Unverified motion or script input")
    doc, chunks = read_glb(model)
    changes = inspect_tracks(doc, chunks[1][1])
    profile = layer(configure(json.loads(graph.read_bytes())), ordered_paths(doc))
    new_scene = bind(json.loads(level.read_bytes()))
    script = inject(safety.read_text(encoding="utf-8"))
    if smooth:
        adjusted, binary = append_filtered_layer(doc, chunks[1][1])
        profile["clipLayers"][0]["clip"] = len(doc["animations"])
    output.mkdir(parents=True, exist_ok=False)
    if smooth:
        with (output / model.name).open("xb") as stream:
            stream.write(encode(adjusted, binary))
    _save(output / graph.name, profile)
    _save(output / "playable.azurelevel", new_scene)
    with (output / "review-focus.lua").open("x", encoding="utf-8", newline="\r\n") as stream:
        stream.write(script)
    result = dict(model=SOURCE_MODEL, graph=SOURCE_GRAPH, safety=SAFETY, scene=sha(level),
                  clip=SOURCE_CLIP, tracks=changes, smoothed=smooth,
                  output={p.name: sha(p) for p in sorted(output.iterdir())})
    _save(output / "expression.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("project", "level", "output"):
        parser.add_argument(field, type=Path)
    parser.add_argument("--smooth", action="store_true", help="Append a separate band-limited facial layer")
    args = parser.parse_args()
    print(json.dumps(prepare(args.project, args.level, args.output, args.smooth), indent=2, allow_nan=False))
