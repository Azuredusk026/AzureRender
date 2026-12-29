"""Read/write the local binary glTFs used by the project authoring step."""
from __future__ import annotations

import json
from pathlib import Path
import struct

import numpy as np


def load(path: Path) -> tuple[dict, bytearray]:
    raw = path.read_bytes()
    magic, version, size, count, kind = struct.unpack_from("<4sIII4s", raw)
    if (magic, version, size, kind) != (b"glTF", 2, len(raw), b"JSON"):
        raise ValueError(f"Expected a glTF 2 binary file at {path}")
    doc = json.loads(raw[20:20 + count])
    size, kind = struct.unpack_from("<I4s", raw, 20 + count)
    if kind != b"BIN\0" or size + 28 + count != len(raw):
        raise ValueError(f"Missing single binary buffer at {path}")
    return doc, bytearray(raw[28 + count:])


def samples(doc, data, index):
    a = doc["accessors"][index]
    view = doc["bufferViews"][a["bufferView"]]
    offset = view.get("byteOffset", 0) + a.get("byteOffset", 0)
    width = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[a["type"]]
    if a["componentType"] != 5126 or view.get("byteStride", width * 4) != width * 4:
        raise ValueError("Expected a densely packed float accessor")
    return np.frombuffer(data, "<f4", width * a["count"], offset).reshape(-1, width).copy()


def accessor(doc: dict, data: bytearray, values: np.ndarray, bounds=False) -> int:
    values = np.ascontiguousarray(values)
    component = {"<f4": 5126, "<u4": 5125}[values.dtype.str]
    view = len(doc["bufferViews"])
    doc["bufferViews"].append(dict(buffer=0, byteLength=values.nbytes, byteOffset=len(data)))
    data.extend(values.tobytes())
    shape = {1: "SCALAR", 3: "VEC3", 4: "VEC4"}[values.shape[1]]
    info = dict(bufferView=view, componentType=component, count=len(values), type=shape)
    if bounds:
        info.update(min=values.min(axis=0).tolist(), max=values.max(axis=0).tolist())
    doc["accessors"].append(info)
    return len(doc["accessors"]) - 1


def encode(doc: dict, data: bytearray) -> bytes:
    doc["buffers"] = [dict(byteLength=len(data))]
    text = json.dumps(doc, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8")
    text += b" " * (-len(text) % 4)
    data += b"\0" * (-len(data) % 4)
    head = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(text) + len(data), len(text), b"JSON")
    return head + text + struct.pack("<I4s", len(data), b"BIN\0") + data
