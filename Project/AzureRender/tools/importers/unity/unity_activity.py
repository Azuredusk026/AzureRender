"""Restore a mounted controller state and authored, nested skinned objects."""
from __future__ import annotations

import base64
from copy import deepcopy
from pathlib import Path

import numpy as np

from unity_mesh import Model
from unity_rig_choices import copy_surface


def _one(options, label):
    values = list(options)
    if len(values) != 1:
        raise ValueError("Expected one " + label)
    return values[0]


def initial_clip(model, graph, name, parameters=None):
    state = _one((s for s in graph["states"] if s["name"] == name), "initial activity")
    index = state.get("clip")
    if type(index) is not int or not 0 <= index < len(model["animations"]):
        raise ValueError("Activity requires an existing animation")
    if parameters is not None and not isinstance(parameters, dict):
        raise ValueError("Expected activity parameter defaults")
    updates = []
    for key, value in (parameters or {}).items():
        entry = _one((p for p in graph.get("parameters", ()) if p["name"] == key), "activity parameter")
        kind = entry["type"]
        if (kind == "int" and type(value) is int and -(2 ** 31) <= value < 2 ** 31
                or kind == "bool" and type(value) is bool
                or kind == "float" and type(value) in (int, float) and abs(value) <= float(np.finfo(np.float32).max)):
            updates.append((entry, float(value) if kind == "float" else value))
        else:
            raise ValueError("Invalid initial activity parameter value")
    for entry, value in updates:
        entry["default"] = value
    graph["initial"] = name
    return model["animations"][index]


def rows(folder, model, key, expected):
    """Read only the contiguous accessors produced by the Unity importer."""
    row = model["accessors"][key]
    view = model["bufferViews"][row["bufferView"]]
    dtype = {5123: "<u2", 5126: "<f4"}.get(row["componentType"])
    if (row["type"] != expected or not dtype or "sparse" in row or "byteStride" in view
            or row.get("normalized") or row["count"] < 1):
        raise ValueError("Expected dense imported prop data")
    buf = model["buffers"][view.get("buffer", 0)]
    uri = buf["uri"]
    prefix = "data:application/octet-stream;base64,"
    if uri.startswith(prefix):
        raw = base64.b64decode(uri[len(prefix):], validate=True)
    else:
        path = (folder / uri).resolve()
        if Path(uri).name != uri or path.parent != folder.resolve() or path.suffix != ".bin":
            raise ValueError("Expected local prop geometry")
        raw = path.read_bytes()
    count = row["count"] * {"MAT4": 16, "VEC4": 4, "VEC3": 3, "SCALAR": 1}[expected]
    start = view.get("byteOffset", 0)
    offset = row.get("byteOffset", 0)
    if (len(raw) != buf["byteLength"] or min(start, offset) < 0
            or offset + count * np.dtype(dtype).itemsize > view["byteLength"]):
        raise ValueError("Invalid prop buffer range")
    return np.frombuffer(raw, dtype=dtype, count=count, offset=start + offset).reshape(row["count"], -1)


def _bind_nodes(nodes, path, prop):
    # Match each descendant within its immediate parent. Identical names in
    # unrelated portions of the rig may refer to different objects.
    if not path:
        raise ValueError("Missing attachment hierarchy")
    parent = _one((i for i, n in enumerate(nodes) if n.get("name") == path[0]), "anchor joint")
    for name in path[1:]:
        parent = _one((j for j in nodes[parent]["children"] if nodes[j].get("name") == name), "item joint")
    mapping = {}

    def visit(index, joint):
        source = prop["nodes"][index]
        if (index in mapping or joint in mapping.values()
                or nodes[joint].get("name") != source.get("name")):
            raise ValueError("Mismatched prop hierarchy")
        mapping[index] = joint
        for child in source.get("children", ()):
            name = prop["nodes"][child]["name"]
            target = _one((j for j in nodes[joint].get("children", ()) if nodes[j]["name"] == name), "prop bone")
            visit(child, target)

    root = _one(prop["scenes"][prop.get("scene", 0)]["nodes"], "prop root")
    visit(root, parent)
    return mapping


def _append_clip(clip, prop, animation, mapping, offset):
    motion = _one((x for x in prop["animations"] if x["name"] == animation), "prop animation")
    first = len(clip["samplers"])
    paths = {(c["target"]["node"], c["target"]["path"]) for c in clip["channels"]}
    for item in motion["samplers"]:
        clip["samplers"].append(dict(item, input=item["input"] + offset, output=item["output"] + offset))
    for item in deepcopy(motion["channels"]):
        target = item["target"]
        if target["node"] not in mapping:
            raise ValueError("Missing animation joint")
        target["node"] = mapping[target["node"]]
        key = target["node"], target["path"]
        if key in paths or key[1] not in ("rotation", "translation", "scale"):
            raise ValueError("Ambiguous prop motion")
        paths.add(key)
        item["sampler"] += first
        clip["channels"].append(item)


def attach_prop(folder, rig, path, prop, materials, clip, animation, *, events=(), binding=None):
    """Extend one skin in place, retaining all previous joint and node indices."""
    mapping = _bind_nodes(rig["nodes"], path, prop)
    index = _one((i for i, n in enumerate(prop["nodes"]) if "mesh" in n), "skinned prop")
    source = prop["nodes"][index]
    node = rig["nodes"][mapping[index]]
    body = _one(rig["skins"], "body skin")
    item = _one(prop["skins"], "prop skin")
    base = len(body["joints"])
    if ("mesh" in node or source.get("skin") != 0 or base + len(item["joints"]) > 65536
            or not item["joints"] or not all(k in mapping for k in item["joints"])):
        raise ValueError("Invalid prop binding")
    palette = [mapping[k] for k in item["joints"]]
    if set(body["joints"]) & set(palette) or len(set(palette)) != len(palette):
        raise ValueError("Overlapping prop joints")
    matrices = []
    for doc, skin in ((rig, body), (prop, item)):
        matrix = rows(folder, doc, skin["inverseBindMatrices"], "MAT4")
        if len(matrix) != len(skin["joints"]):
            raise ValueError("Invalid prop inverse bind count")
        matrices.append(matrix)
    mesh, slots, offset = copy_surface(rig, prop, source, materials, skinned=True)
    writer = Model()
    writer.data = rig
    first = len(rig["bufferViews"])
    remapped = {}
    for primitive in rig["meshes"][mesh]["primitives"]:
        attrs = primitive["attributes"]
        key = attrs["JOINTS_0"] - offset
        if key not in remapped:
            joints = rows(folder, prop, key, "VEC4")
            if joints.dtype != np.dtype("<u2") or joints.max() >= len(palette):
                raise ValueError("Invalid prop joint index")
            remapped[key] = writer.accessor(joints.astype(np.uint32) + base, "VEC4", 5123)
        attrs["JOINTS_0"] = remapped[key]
    body["joints"].extend(palette)
    body["inverseBindMatrices"] = writer.accessor(np.concatenate(matrices), "MAT4")
    for event_clip, name, delay in events:
        if not 0 <= delay < 600:
            raise ValueError("Invalid prop event time")
        start = len(event_clip["samplers"])
        _append_clip(event_clip, prop, name, mapping, offset)
        shifted = {}
        for sampler in event_clip["samplers"][start:]:
            key = sampler["input"] - offset
            if key not in shifted:
                times = rows(folder, prop, key, "SCALAR").ravel()
                if not np.all(np.isfinite(times)) or times[0] < 0 or np.any(np.diff(times) <= 0):
                    raise ValueError("Invalid prop animation times")
                native = (times.astype(np.float64) + delay).astype("<f4")
                # A positive offset can merge adjacent representable instants.
                # Keep the last full key at each instant, including both slopes.
                keep = np.r_[native[1:] != native[:-1], True]
                shifted[key] = writer.accessor(native[keep], "SCALAR"), keep
            sampler["input"], keep = shifted[key]
            if not keep.all():
                source_key = sampler["output"] - offset
                kind = prop["accessors"][source_key]["type"]
                values = rows(folder, prop, source_key, kind)
                stride = 3 if sampler.get("interpolation") == "CUBICSPLINE" else 1
                if len(values) != len(keep) * stride:
                    raise ValueError("Mismatched prop animation keys")
                sampler["output"] = writer.accessor(values[np.repeat(keep, stride)], kind)
    if binding is not None:
        binding["joint"] = mapping[index]
    for view in rig["bufferViews"][first:]:
        view["buffer"] = len(rig["buffers"])
    data = base64.b64encode(writer.buffer).decode("ascii")
    rig["buffers"].append({"uri": "data:application/octet-stream;base64," + data, "byteLength": len(writer.buffer)})
    node.update(mesh=mesh, skin=0)
    _append_clip(clip, prop, animation, mapping, offset)
    return slots
