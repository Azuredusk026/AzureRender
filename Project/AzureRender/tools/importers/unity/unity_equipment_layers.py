"""Compile bounded, independent visibility choices on an existing Animator.

An axis is a list of sets of rigid or skinned surfaces. Each cell occupies a
half-open interval of a one-second stepped clip. The midpoint avoids rounding
to a neighbour. Packing several small axes leaves the authored layers intact.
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
    for view in rig["bufferViews"][base:]:
        view["buffer"] = len(rig["buffers"])
    data = base64.b64encode(model.buffer).decode("ascii")
    rig["buffers"].append({"uri": "data:application/octet-stream;base64," + data, "byteLength": len(model.buffer)})
    state = {"name": name, "clip": len(rig["animations"]), "loop": False, "timeParameter": name, "duration": 1.0}
    rig["animations"].append(clip)
    parameters.append({"name": name, "type": "float", "default": (first + .5) / total})
    graph["schemaVersion"] = 7
    graph.setdefault("inertialization", {"schemaVersion": 1})
    graph["graphLayers"].append({"id": name, "weight": 1., "blendMode": "override",
                                 "graph": {"schemaVersion": 6, "initial": name,
                                           "states": [state], "transitions": []}})
    return {"parameter": name, "axes": [a["slot"] for a in axes], "sizes": sizes}


def compile_switches(rig, graph, axes):
    used, names = set(), set()
    for axis in axes:
        if (not 0 <= axis["initial"] < len(axis["choices"]) or type(axis["slot"]) is not int
                or axis["slot"] in names):
            raise ValueError("Invalid equipment axis")
        names.add(axis["slot"])
        targets = set().union(*axis["choices"])
        if not targets or any(not 0 < n < len(rig["nodes"]) for n in targets):
            raise ValueError("Missing equipment surface")
        if targets & used:
            raise ValueError("A surface cannot belong to multiple equipment axes")
        used.update(targets)
    free = 7 - len(graph.setdefault("graphLayers", []))
    return [_compile(rig, graph, group) for group in _partition(axes, free)]
