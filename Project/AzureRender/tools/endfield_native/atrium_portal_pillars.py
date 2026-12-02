"""Derive static colliders from the captured atrium portal pillars."""

import hashlib
import json
from pathlib import Path
import struct

from fit_captured_emitter_phase import unique


SOURCE_FILE = Path("structure/native-acc193b8d13ad487.glb")
SOURCE_ASSET = "48082a40-d3d1-4094-b588-62a783245b28"
SOURCE_SHA256 = "f6b3a4db3a476a5aef3cbbdf5825dce10e5f065aaeee582bacd7983a59f2783c"
WORLD_ORIGIN = [0.07227283716201782, 1.061997652053833, 37.1617546081543]
WORLD_YAW = 5.008955668017734e-06
COLLISION_FILE = "portal-pillar-collision.glb"
COLLISION_ASSET = "8532bdb0-caf5-5a20-8bc1-4c82f8a12b6a"


def captured_geometry(path):
    """Read the source primitive and its verified world placement."""
    import numpy as np
    from endfield_native.mesh_uv import _read
    from retarget_animation import read_glb

    document, chunks = read_glb(path)
    mesh, = document["meshes"]
    primitive, = mesh["primitives"]
    binary, = [data for kind, data in chunks if kind == 0x004e4942]
    if primitive.get("mode", 4) != 4:
        raise ValueError("Expected a triangle mesh for the atrium portal pillars")
    positions = _read(document, binary, primitive["attributes"]["POSITION"], "VEC3", (5126,))
    indices = _read(document, binary, primitive["indices"], "SCALAR", (5123, 5125)).reshape(-1, 3)
    if len(indices) != 2549:
        raise ValueError("Unexpected atrium portal structural triangle count")
    angle = np.radians(WORLD_YAW)
    sine, cosine = np.sin(angle), np.cos(angle)
    basis = np.array([[cosine, 0, -sine], [0, 1, 0], [-sine, 0, -cosine]])
    return positions, indices, positions @ basis.T + WORLD_ORIGIN


def collision_mesh(path):
    """Keep the two pillar surfaces alongside the central passage."""
    import numpy as np

    source = path.read_bytes()
    if hashlib.sha256(source).hexdigest() != SOURCE_SHA256:
        raise ValueError("Unexpected captured atrium portal mesh")
    positions, indices, world = captured_geometry(path)
    triangles = world[indices]
    low, high = triangles.min(axis=1), triangles.max(axis=1)
    right, left = low[:, 0] > 5.75, high[:, 0] < -5.60
    a, b, c = np.moveaxis(triangles, 1, 0)
    normals = np.cross(b - a, c - a)
    side = abs(normals[:, 1]) < .5 * np.linalg.norm(normals, axis=1)
    pillar = (low[:, 2] >= 24.10) & (high[:, 2] <= 28.55)
    front_joint = ((low[:, 2] >= 22.0) & (high[:, 2] >= 24.20) & (high[:, 2] <= 24.60) &
                   (high[:, 0] <= 7.23) & (low[:, 0] >= -7.086))
    near_floor = (low[:, 1] <= 3.25) & (high[:, 1] >= .60)
    selected = side & (pillar | front_joint) & near_floor
    if (np.count_nonzero(selected & right), np.count_nonzero(selected & left)) != (69, 69):
        raise ValueError("Unexpected atrium portal pillar surface coverage")
    used, remapped = np.unique(indices[selected & (right | left)], return_inverse=True)
    vertices = positions[used]
    faces = remapped.astype("<u2")
    position_bytes = vertices.astype("<f4").tobytes()
    index_bytes = faces.tobytes()
    binary = position_bytes + index_bytes
    binary += b"\0" * (-len(binary) % 4)
    document = {
        "asset": {"version": "2.0"},
        "scene": 0,
        "scenes": [{"nodes": [0]}],
        "nodes": [{"mesh": 0}],
        "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "indices": 1}]}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": len(vertices), "type": "VEC3",
             "min": vertices.min(axis=0).tolist(), "max": vertices.max(axis=0).tolist()},
            {"bufferView": 1, "componentType": 5123, "count": faces.size, "type": "SCALAR"},
        ],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(position_bytes)},
            {"buffer": 0, "byteOffset": len(position_bytes), "byteLength": len(index_bytes)},
        ],
        "buffers": [{"byteLength": len(binary)}],
    }
    encoded = json.dumps(document, separators=(",", ":")).encode()
    encoded += b" " * (-len(encoded) % 4)
    return (struct.pack("<III", 0x46546c67, 2, 28 + len(encoded) + len(binary)) +
            struct.pack("<II", len(encoded), 0x4e4f534a) + encoded +
            struct.pack("<II", len(binary), 0x004e4942) + binary)


def portal_pillar_assets(project, mounts, scene):
    _, draw = unique(scene["nodes"], "id", "exchange-node-17926049248405956-668")
    _, parent = unique(scene["nodes"], "id", draw["parentId"])
    _, basis = unique(scene["nodes"], "id", "captured-world-basis")
    _, resource = unique(scene["resources"], "id", draw["resourceId"])
    if (resource.get("asset") != SOURCE_ASSET or
            draw["components"]["azure.renderable"]["data"] != {"primitiveIndex": 0, "visible": True} or
            draw["components"]["azure.transform"]["data"] != {
                "rotation": [0, 0, 0], "translation": [0, 0, 0], "scale": [1, 1, 1]} or
            parent.get("parentId") != basis["id"] or
            parent["components"]["azure.transform"]["data"] != {
                "rotation": [180, WORLD_YAW, 180],
                "translation": [-WORLD_ORIGIN[0], *WORLD_ORIGIN[1:]], "scale": [1, 1, 1]} or
            basis.get("parentId") or basis["components"]["azure.transform"]["data"] != {
                "rotation": [0, 0, 0], "translation": [0, 0, 0], "scale": [-1, 1, 1]}):
        raise ValueError("Unexpected atrium portal pillar draw or transform")
    identity = "portal-pillar-collision"
    destination = Path(mounts["assets"]) / COLLISION_FILE
    metadata_path = destination.with_suffix(".glb.azmeta")
    if (any(node["id"] == identity for node in scene["nodes"]) or
            (project / destination).exists() or (project / metadata_path).exists()):
        raise ValueError("Atrium portal pillar collision is already installed")
    payload = collision_mesh(project / mounts["back"] / SOURCE_FILE)
    scene["nodes"].append({
        "id": identity,
        "name": "中庭门架柱碰撞",
        "resourceId": "",
        "components": {
            "azure.transform": {"type": "azure.transform", "version": 1,
                                "data": {"translation": WORLD_ORIGIN, "rotation": [0, WORLD_YAW, 0],
                                         "scale": [1, 1, -1]}},
            "azure.rigid-body": {"type": "azure.rigid-body", "version": 3,
                                 "data": {"shape": "mesh", "mesh": COLLISION_ASSET}},
            "azure.renderable": {"type": "azure.renderable", "version": 1,
                                  "data": {"visible": False}},
        },
    })
    metadata = {"schemaVersion": 1, "id": COLLISION_ASSET, "settings": {}, "dependencies": []}
    return {destination: payload, metadata_path: (json.dumps(metadata) + "\n").encode()}
