"""Compile bounded, independent visibility choices on an existing Animator.

An axis is a list of sets of rigid or skinned surfaces. Each cell occupies a
half-open interval of a one-second stepped clip. The midpoint avoids rounding
to a neighbour. Native visibility sets consume the same midpoint per axis
and share a single layer, without enumerating the Cartesian product.
"""
from __future__ import annotations

import base64
from itertools import product
from math import prod

import numpy as np

from unity_clip_bindings import Channel
from unity_mesh import Model


def _partition(axes, available):
    if not axes:
        return []
    if available <= 0:
        raise ValueError("No free Animator layer for equipment")
    bins = [[] for _ in range(min(available, len(axes)))]
    costs = [1] * len(bins)
    for axis in sorted(axes, key=lambda item: -len(item["choices"])):
        index = min(range(len(bins)), key=lambda i: (costs[i], len(bins[i])))
        costs[index] *= len(axis["choices"])
        if costs[index] > 128:
            raise ValueError("Equipment layer exceeds the bounded step table")
        bins[index].append(axis)
    return bins


def _compile(rig, graph, axes):
    name = "Equipment" + "_".join(str(axis["slot"]) for axis in axes)
    parameters = graph.setdefault("parameters", [])
    if (any(p["name"] == name for p in parameters) or any(p["id"] == name for p in graph["graphLayers"])
            or len(name) > 64):
        raise ValueError("Unavailable equipment parameter")
    sizes = [len(axis["choices"]) for axis in axes]
    total = prod(sizes)
    cells = [set().union(*parts) for parts in product(*(axis["choices"] for axis in axes))]
    first = 0
    for axis, size in zip(axes, sizes):
        first = first * size + axis["initial"]
    shapes = []
    for i, axis in enumerate(axes):
        if shape := axis.get("shape"):
            stride = prod(sizes[i+1:])
            samples = [shape["values"][n // stride % sizes[i]] for n in range(total)]
            shapes.append((shape["node"], shape["target"], samples))
    _layer(rig, graph, name, cells, first, shapes)
    parameters.append({"name": name, "type": "float", "default": (first + .5) / total})
    return {"parameter": name, "axes": [a["slot"] for a in axes], "sizes": sizes}


def _weights(rig, node):
    item = rig["nodes"][node]
    return item.get("weights") or rig["meshes"][item["mesh"]].get("weights", [])


def _layer(rig, graph, name, cells, first, shapes=()):
    total = len(cells)
    model = Model()
    model.data = rig
    base = len(rig["bufferViews"])
    clip = {"name": name, "channels": [], "samplers": []}
    clock = len(rig["nodes"])
    rig["nodes"][0].setdefault("children", []).append(clock)
    rig["nodes"].append({"name": name + "Clock"})
    Channel(clock, "scale", [0., 1.], np.ones((2, 3)), "STEP").write(model, clip)
    times = np.linspace(0., 1., total + 1)
    for index in sorted(set().union(*cells)):
        target = rig["nodes"][index].setdefault("extensions", {})
        target["AZURE_node_opacity"] = {"schemaVersion": 1, "opacity": int(index in cells[first])}
        values = np.array([float(index in cell) for cell in [*cells, cells[-1]]])
        Channel(index, "opacity", times, values, "STEP").write(model, clip)
    masks = []
    for node, target, samples in shapes:
        values = np.tile(np.array(_weights(rig, node), dtype="<f4"), (total+1, 1))
        values[:, target] = [*samples, samples[-1]]
        # Other active facial or prop layers retain ownership of their targets.
        rig["nodes"][node]["weights"] = values[first].tolist()
        Channel(node, "weights", times, values, "STEP").write(model, clip)
        masks.append({"clip": len(rig["animations"]), "node": node, "targets": [target]})
    for view in rig["bufferViews"][base:]:
        view["buffer"] = len(rig["buffers"])
    data = base64.b64encode(model.buffer).decode("ascii")
    rig["buffers"].append({"uri": "data:application/octet-stream;base64," + data, "byteLength": len(model.buffer)})
    state = {"name": name, "clip": len(rig["animations"]), "loop": not cells, "duration": 1.0}
    if cells:
        state["timeParameter"] = name
    rig["animations"].append(clip)
    graph["schemaVersion"] = 7
    graph.setdefault("inertialization", {"schemaVersion": 1})
    graph["graphLayers"].append({"id": name, "weight": 1., "blendMode": "override",
                                 "graph": {"schemaVersion": 6, "initial": name,
                                           "states": [state], "transitions": []}})
    if masks:
        graph["graphLayers"][-1]["morphChannels"] = masks
    return graph["graphLayers"][-1]


def _native(rig, graph, axes):
    layer = "EquipmentVisibility"
    layers = graph.get("graphLayers", [])
    params = {p["name"] for p in graph.get("parameters", [])}
    occupied = {row["id"] for row in layers} | params
    if len(layers) >= 7 or layer in occupied or len(axes) > 32 or len(params) + len(axes) > 128:
        raise ValueError("No space for equipment visibility sets")
    used = {node for row in layers for group in row.get("visibilitySets", [])
            for choice in group["choices"] for node in choice}
    selectors, controls, inputs = [], [], []
    for axis in axes:
        count = len(axis["choices"])
        key = "Equipment" + str(axis["slot"])
        if not 2 <= count <= 32 or key in occupied or len(key) > 64:
            raise ValueError("Invalid visibility selector or choice count")
        choices = [sorted(set(nodes)) for nodes in axis["choices"]]
        members = set().union(*choices)
        if len(members) > 4096 or members & used:
            raise ValueError("Visibility sets require disjoint node lists of at most 4096 members")
        used.update(members)
        selectors.append({"parameter": key, "encoding": "normalized", "choices": choices})
        inputs.append({"name": key, "type": "float", "default": (axis["initial"] + .5) / count})
        controls.append({"parameter": key, "axes": [axis["slot"]], "sizes": [count]})
    # Keep the initial offline pose and live selector in agreement.
    for axis in axes:
        visible = set(axis["choices"][axis["initial"]])
        for index in set().union(*axis["choices"]):
            ext = rig["nodes"][index].setdefault("extensions", {})
            ext["AZURE_node_opacity"] = {"schemaVersion": 1, "opacity": int(index in visible)}
    if "AZURE_node_opacity" not in rig.setdefault("extensionsUsed", []):
        rig["extensionsUsed"].append("AZURE_node_opacity")
    graph.setdefault("parameters", []).extend(inputs)
    graph.setdefault("graphLayers", [])
    _layer(rig, graph, layer, [], 0)["visibilitySets"] = selectors
    return controls


def _unmask_containers(rig, graph, selected):
    """Delegate an otherwise permanently hidden group to its equipment leaves."""
    nodes = rig["nodes"]
    parents = {child: i for i, row in enumerate(nodes) for child in row.get("children", [])}
    locked = {track["node"] for clip in rig.get("animations", [])
              for track in clip.get("extensions", {}).get("AZURE_node_opacity", {}).get("channels", [])}
    locked.update(i for layer in graph.get("graphLayers", []) for selection in layer.get("visibilitySets", [])
                  for option in selection["choices"] for i in option)
    candidates, other = set(), set()
    for i, row in enumerate(nodes):
        if i not in selected and "mesh" not in row:
            continue
        # A mesh on a sibling branch outside this selector must stay hidden.
        bucket = candidates if i in selected else other
        chain = set()
        while i in parents:
            i = parents[i]
            if i in chain:
                raise ValueError("Cycle in equipment hierarchy")
            chain.add(i)
            bucket.add(i)
    for i in candidates - other - locked - selected - {0}:
        node = nodes[i]
        ext = node.get("extensions", {})
        if "mesh" not in node and ext.get("AZURE_node_opacity", {}).get("opacity") == 0:
            del ext["AZURE_node_opacity"]
            if not ext:
                del node["extensions"]


def compile_switches(rig, graph, axes, *, visibility_sets=False):
    if type(visibility_sets) is not bool:
        raise ValueError("Expected boolean visibilitySets")
    axes = list(axes)
    used, names, shapes = set(), set(), set()
    for axis in axes:
        if (type(axis["initial"]) is not int or not 0 <= axis["initial"] < len(axis["choices"])
                or type(axis["slot"]) is not int
                or axis["slot"] in names):
            raise ValueError("Invalid equipment axis")
        names.add(axis["slot"])
        if "shape" in axis:
            shape = axis["shape"]
            node, target, values = shape["node"], shape["target"], shape["values"]
            if (type(node) is not int or not 0 < node < len(rig["nodes"]) or node in shapes
                    or "mesh" not in rig["nodes"][node] or type(target) is not int
                    or not 0 <= target < min(64, len(_weights(rig, node)))
                    or len(values) != len(axis["choices"])
                    or any(type(v) not in (int, float) or not 0 <= v <= 1 for v in values)):
                raise ValueError("Invalid or duplicate equipment morph")
            shapes.add(node)
        targets = set().union(*axis["choices"])
        if not targets or any(type(n) is not int or not 0 < n < len(rig["nodes"]) for n in targets):
            raise ValueError("Missing equipment surface")
        if targets & used:
            raise ValueError("A surface cannot belong to multiple equipment axes")
        used.update(targets)
    # Morph channels use the normal stepped sampler even with native visibility sets.
    direct = [a for a in axes if visibility_sets and "shape" not in a]
    sampled = [a for a in axes if not visibility_sets or "shape" in a]
    free = 7 - len(graph.setdefault("graphLayers", [])) - bool(direct)
    groups = _partition(sampled, free)
    _unmask_containers(rig, graph, used)
    controls = _native(rig, graph, direct) if direct else []
    return controls + [_compile(rig, graph, group) for group in groups]
