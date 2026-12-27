"""Recover baked lighting on a copy of a packed Unity glTF export."""
from copy import deepcopy

import numpy as np


def _entry(rows, index):
    if type(index) is not int or not 0 <= index < len(rows):
        raise ValueError("Invalid atlas document index")
    return rows[index]


def _array(document, buffer, index, vector):
    accessor = _entry(document["accessors"], index)
    view = _entry(document["bufferViews"], accessor["bufferView"])
    dtype = {5126: "<f4"} if vector else {5123: "<u2", 5125: "<u4"}
    component = accessor["componentType"]
    if (accessor["type"] != ("VEC2" if vector else "SCALAR") or component not in dtype
            or view.get("buffer", 0) != 0 or "byteStride" in view or "sparse" in accessor):
        raise ValueError("Expected a packed Unity atlas accessor")
    offset = accessor.get("byteOffset", 0)
    start = view.get("byteOffset", 0)
    count = accessor["count"] * (2 if vector else 1)
    size = count * np.dtype(dtype[component]).itemsize
    if (min(offset, start) < 0 or count <= 0 or offset + size > view["byteLength"]
            or start + view["byteLength"] > len(buffer)):
        raise ValueError("Invalid atlas buffer range")
    values = np.frombuffer(buffer, dtype[component], offset=start + offset, count=count)
    if vector and not np.isfinite(values).all():
        raise ValueError("Non-finite lightmap coordinates")
    return values.reshape(-1, 2) if vector else values


def _area(triangles):
    points = triangles.astype(np.float64)
    a, b = points[:, 1] - points[:, 0], points[:, 2] - points[:, 0]
    return a[:, 0]*b[:, 1] - a[:, 1]*b[:, 0]


def collapsed_chart(document, buffer, primitive, source, baked):
    if len(source) != len(baked) or primitive.get("mode", 4) != 4:
        raise ValueError("Expected matching atlas streams and triangle topology")
    if "indices" in primitive:
        indices = _array(document, buffer, primitive["indices"], False)
    else:
        indices = np.arange(len(source), dtype=np.uint32)
    if len(indices) % 3 or len(indices) == 0 or indices.max() >= len(source):
        raise ValueError("Invalid atlas triangle list")
    # Bound scratch memory even when the renderer references a large shared mesh.
    for start in range(0, len(indices), 3*65536):
        corners = indices[start:start+3*65536].reshape(-1, 3)
        atlas = baked[corners]
        boundary = ((atlas == 0) | (atlas == 1)).any(axis=2).sum(axis=1) >= 2
        if (boundary & (_area(source[corners]) != 0) & (_area(atlas) == 0)).any():
            return True
    return False


def repair_clamped_lightmap(document, buffer, uv_source):
    """Return a corrected document or None. Source buffers and author UVs stay intact."""
    if uv_source != "uv0-clamp":
        return None
    invalid = set()
    for mesh in document["meshes"]:
        for prim in mesh["primitives"]:
            if "material" not in prim:
                continue
            slot = prim["material"]
            if "azureLightmap" not in _entry(document["materials"], slot).get("extras", {}):
                continue
            uv = prim["attributes"]
            source = _array(document, buffer, uv["TEXCOORD_0"], True)
            baked = _array(document, buffer, uv["TEXCOORD_1"], True)
            if collapsed_chart(document, buffer, prim, source, baked):
                invalid.add(slot)
    if not invalid:
        return None
    fixed = deepcopy(document)
    for slot in invalid:
        del fixed["materials"][slot]["extras"]["azureLightmap"]
    return fixed
