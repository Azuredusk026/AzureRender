"""Attach an ozz skeleton archive to a new glTF asset."""

import argparse
import base64
import json
import struct
from pathlib import Path


EXTENSION = "AZURE_ozz_skeleton"
JSON_CHUNK = 0x4E4F534A
BIN_CHUNK = 0x004E4942


def chunk(data, kind, pad):
    data += pad * (-len(data) % 4)
    return struct.pack("<II", len(data), kind) + data


def read_glb(content):
    if len(content) < 28:
        raise ValueError("Incomplete GLB header")
    magic, version, length = struct.unpack_from("<4sII", content)
    text_size, text_kind = struct.unpack_from("<II", content, 12)
    if (magic, version, length, text_kind) != (b"glTF", 2, len(content), JSON_CHUNK):
        raise ValueError("Expected a glTF 2.0 binary asset")
    bin_header = 20 + text_size
    if bin_header + 8 > len(content):
        raise ValueError("Missing GLB binary chunk")
    bin_size, bin_kind = struct.unpack_from("<II", content, bin_header)
    start = bin_header + 8
    if bin_kind != BIN_CHUNK or start + bin_size != len(content):
        raise ValueError("Expected exactly one embedded GLB binary chunk")
    graph = json.loads(content[20:bin_header])
    buffers = graph["buffers"]
    if len(buffers) != 1 or "uri" in buffers[0]:
        raise ValueError("Expected one embedded GLB buffer")
    size = buffers[0]["byteLength"]
    if not 0 <= size <= bin_size:
        raise ValueError("GLB buffer exceeds its binary chunk")
    return graph, content[start:start + size]


def attach(source, destination, archive):
    suffix = source.suffix.lower()
    if suffix not in (".gltf", ".glb") or destination.suffix.lower() != suffix:
        raise ValueError("Use matching .gltf or .glb paths")
    if not archive or len(archive) > 1024 * 1024:
        raise ValueError("Skeleton archive falls outside the loader byte budget")
    content = source.read_bytes()
    if suffix == ".glb":
        graph, binary = read_glb(content)
        binary += bytes(-len(binary) % 4)
        view = {"buffer": 0, "byteOffset": len(binary), "byteLength": len(archive)}
        binary += archive
        graph["buffers"][0]["byteLength"] = len(binary)
    else:
        graph = json.loads(content)
        buffers = graph.setdefault("buffers", [])
        view = {"buffer": len(buffers), "byteLength": len(archive)}
        uri = "data:application/octet-stream;base64," + base64.b64encode(archive).decode("ascii")
        buffers.append({"byteLength": len(archive), "uri": uri})

    extensions = graph.setdefault("extensions", {})
    if EXTENSION in extensions:
        raise ValueError("The asset already contains an ozz skeleton")
    used = graph.setdefault("extensionsUsed", [])
    if EXTENSION not in used:
        used.append(EXTENSION)
    views = graph.setdefault("bufferViews", [])
    extensions[EXTENSION] = {"bufferView": len(views)}
    views.append(view)
    text = json.dumps(graph, separators=(",", ":")).encode()
    if suffix == ".glb":
        payload = chunk(text, JSON_CHUNK, b" ") + chunk(binary, BIN_CHUNK, b"\0")
        text = struct.pack("<4sII", b"glTF", 2, 12 + len(payload)) + payload
    with destination.open("xb") as output:
        output.write(text)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("archive", type=Path)
    parser.add_argument("destination", type=Path)
    args = parser.parse_args()
    attach(args.source, args.destination, args.archive.read_bytes())
