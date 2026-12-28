"""Attach rigid accessories to animated nodes and compile exclusive opacity layers."""

from __future__ import annotations

import base64
from copy import deepcopy

import numpy as np

from unity_clip_bindings import Channel
from unity_material import bind_slot
from unity_mesh import Model


def mount_surface(rig, joint, item, materials):
    """Merge one standalone rigid mesh into its existing animated transform."""
    target = rig["nodes"][joint]
    if "mesh" in target:
        raise ValueError("Decoration joint is occupied")
    if len(item["nodes"]) != 1 or "skin" in item["nodes"][0] or "skins" in item:
        raise ValueError("Expected a single rigid decoration")
    source = item["nodes"][0]
    if any(key in source for key in ("translation", "rotation", "scale", "matrix")):
        raise ValueError("Rigid decoration needs local-space vertices")
    target["mesh"], slots, _ = copy_surface(rig, item, source, materials, skinned=False)
    return slots


def copy_surface(rig, item, source, materials, *, skinned):
    """Rebase generated geometry and materials. The caller owns the skin palette."""
    mesh = deepcopy(item["meshes"][source["mesh"]])
    offsets = {name: len(rig.setdefault(name, [])) for name in ("buffers", "bufferViews", "accessors")}
    rig["buffers"].extend(deepcopy(item["buffers"]))
    for view in item["bufferViews"]:
        rig["bufferViews"].append(dict(view, buffer=view.get("buffer", 0) + offsets["buffers"]))
    for accessor in item["accessors"]:
        if "sparse" in accessor:
            raise ValueError("Sparse accessory data requires densification")
        rig["accessors"].append(dict(accessor, bufferView=accessor["bufferView"] + offsets["bufferViews"]))
    model, single = Model(), Model()
    model.data = rig
    mapping, slots = {}, {}
    for primitive in mesh["primitives"]:
        attrs = primitive["attributes"]
        if "targets" in primitive or any((k in attrs) != skinned for k in ("JOINTS_0", "WEIGHTS_0")):
            raise ValueError("Unexpected morph targets or skin data in decoration")
        primitive["indices"] += offsets["accessors"]
        for name in primitive["attributes"]:
            primitive["attributes"][name] += offsets["accessors"]
        index = primitive["material"]
        if index not in mapping:
            single.data = dict(item, materials=[item["materials"][index]])
            slot = len(rig.setdefault("materials", []))
            mapping[index], (key, value) = bind_slot(model, single, materials[f"unity-slot-{index}"], slot)
            slots[key] = value
        primitive["material"] = mapping[index]
    rig["meshes"].append(mesh)
    return len(rig["meshes"]) - 1, slots, offsets["accessors"]


def add_choice_layer(rig, graph, name, choices, initial):
    """Use a stepped override with no writes to the character's transform tracks."""
    parameters = graph.setdefault("parameters", [])
    layers = graph.setdefault("graphLayers", [])
    if len(layers) >= 7 or any(p["name"] == name for p in parameters) or any(l["id"] == name for l in layers):
        raise ValueError("Unavailable animation layer or duplicate decoration parameter")
    if not 1 <= initial <= len(choices) <= 16 or len(set(choices)) != len(choices):
        raise ValueError("Invalid decoration choices")
    nodes = rig["nodes"]
    for index in choices:
        if index is not None:
            target = nodes[index].setdefault("extensions", {})
            target["AZURE_node_opacity"] = {"schemaVersion": 1, "opacity": int(index == choices[initial-1])}

    # glTF needs at least one standard animation channel in addition to the
    # extension. Its inert leaf must never overwrite real joint motion.
    clock = len(nodes)
    nodes[0].setdefault("children", []).append(clock)
    nodes.append({"name": "ChoiceClock_" + name})
    model = Model()
    model.data = rig
    base = len(rig["bufferViews"])
    states, transitions = [], []
    for n, chosen in enumerate(choices, 1):
        label = name + "-" + str(n)
        clip = {"name": label, "channels": [], "samplers": []}
        Channel(clock, "scale", [0., 1.], np.ones((2, 3)), "STEP").write(model, clip)
        for index in choices:
            if index is not None:
                values = np.full(2, float(index == chosen))
                Channel(index, "opacity", [0., 1.], values, "STEP").write(model, clip)
        states.append({"name": label, "clip": len(rig["animations"]), "loop": True})
        rig["animations"].append(clip)
    for source in states:
        for n, target in enumerate(states, 1):
            if source is not target:
                transitions.append({"from": source["name"], "to": target["name"], "blendSeconds": 0.0,
                                    "conditions": [{"parameter": name, "op": "==", "value": n}]})
    for view in rig["bufferViews"][base:]:
        view["buffer"] = len(rig["buffers"])
    data = base64.b64encode(model.buffer).decode("ascii")
    rig["buffers"].append({"uri": "data:application/octet-stream;base64," + data, "byteLength": len(model.buffer)})
    parameters.append({"name": name, "type": "int", "default": initial})
    graph["schemaVersion"] = 7
    graph.setdefault("inertialization", {"schemaVersion": 1})
    layers.append({"id": name, "weight": 1.0, "blendMode": "override",
                   "graph": {"schemaVersion": 6, "initial": states[initial-1]["name"],
                             "states": states, "transitions": transitions}})
