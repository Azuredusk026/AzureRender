"""Build separate, texture-free collision assets for static indexed project meshes."""
import copy
import hashlib
import uuid

import numpy as np

from ..retarget_animation import read_glb
from .atrium_lighting_profile import accessor, digest, read, require
from .atrium_sign_probe import _json
from .atrium_surface_layers import pack


def triangle_stream(doc, binary):
    """Return the exact ordered local triangle bytes for a single rigid glTF node."""
    require(doc["asset"]["version"] == "2.0" and not any(doc.get(k) for k in
            ("extensionsUsed", "extensionsRequired", "skins", "animations")),
            "Expected a rigid, uncompressed mesh")
    require(len(doc["nodes"]) == len(doc["meshes"]) == len(doc["scenes"]) == 1
            and doc.get("scene", 0) == 0 and doc["scenes"][0]["nodes"] == [0]
            and doc["nodes"][0]["mesh"] == 0 and set(doc["nodes"][0]) <= {"mesh", "name"},
            "A single untransformed mesh is required")
    require(len(doc["buffers"]) == 1 and "uri" not in doc["buffers"][0]
            and doc["buffers"][0]["byteLength"] <= len(binary), "Invalid rigid mesh buffer")
    output = bytearray()
    for draw in doc["meshes"][0]["primitives"]:
        require(draw.get("mode", 4) == 4 and "indices" in draw and not draw.get("targets")
                and not draw.get("extensions") and not any(
                    name.startswith(("JOINTS_", "WEIGHTS_")) for name in draw["attributes"]),
                "Expected indexed rigid triangles")
        pos, idx = draw["attributes"]["POSITION"], draw["indices"]
        for key, kind, types in ((pos, "VEC3", (5126,)), (idx, "SCALAR", (5123, 5125))):
            require(type(key) is int and 0 <= key < len(doc["accessors"]), "Invalid accessor index")
            acc = doc["accessors"][key]
            view = acc["bufferView"]
            require(acc["type"] == kind and acc["componentType"] in types
                    and type(view) is int and 0 <= view < len(doc["bufferViews"]),
                    "Invalid triangle format")
            block = doc["bufferViews"][view]
            offset = block.get("byteOffset", 0)
            require(offset >= 0 and offset + block["byteLength"] <= doc["buffers"][0]["byteLength"],
                    "View exceeds declared buffer")
        points = accessor(doc, binary, pos)
        indices = accessor(doc, binary, idx).reshape(-1)
        require(np.isfinite(points).all() and not len(indices) % 3 and indices.max() < len(points),
                "Invalid triangle data")
        output.extend(points[indices].tobytes())
    require(len(output) > 0, "No triangles")
    return bytes(output)


def geometry_glb(stream):
    """Keep draw order, winding and 32-bit positions, including signed zero."""
    require(len(stream) > 0 and len(stream) % 36 == 0, "Malformed triangle stream")
    vertices = np.frombuffer(stream, "<f4").reshape(-1, 3)
    require(np.isfinite(vertices).all(), "Non-finite position")
    n = len(vertices)
    indices = np.arange(n, dtype="<u2" if n <= 65535 else "<u4")
    views = [dict(buffer=0, byteOffset=0, byteLength=len(stream), target=34962),
             dict(buffer=0, byteOffset=len(stream), byteLength=indices.nbytes, target=34963)]
    data = [dict(bufferView=0, count=n, type="VEC3", componentType=5126,
                 min=vertices.min(0).tolist(), max=vertices.max(0).tolist()),
            dict(bufferView=1, count=n, type="SCALAR",
                 componentType=5123 if indices.itemsize == 2 else 5125)]
    doc = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
               meshes=[dict(primitives=[dict(attributes={"POSITION": 0}, indices=1)])],
               bufferViews=views, accessors=data)
    binary = stream + indices.tobytes()
    encoded = pack(doc, binary)
    require(triangle_stream(doc, binary) == stream, "Collision stream changed")
    return encoded


def derive(level, files):
    """Build immutable sidecars. Only mesh references on rigid bodies may change."""
    scene = copy.deepcopy(level)
    references = {}
    for node in scene["nodes"]:
        components = node.get("components", {})
        body = components.get("azure.rigid-body", {}).get("data", {})
        if body.get("shape") == "mesh" and body.get("mesh"):
            references.setdefault(body["mesh"], []).append(body)
    additions, audit, ids = {}, {}, set()
    for meta, (path, expected) in sorted(files.items()):
        if not meta.endswith(".azmeta"):
            continue
        require(digest(path) == expected, "Metadata differs from inventory")
        key = read(path)["id"]
        require(key not in ids, "Duplicate project asset ID")
        ids.add(key)
        if key not in references or not meta.endswith(".glb.azmeta"):
            continue
        source = meta[:-len(".azmeta")]
        src, marker = files[source]
        require(digest(src) == marker, "Visual asset differs from inventory")
        doc, chunks = read_glb(src)
        if not doc.get("images"):
            continue
        binary, = [payload for kind, payload in chunks if kind == 0x004E4942]
        stream = triangle_stream(doc, binary)
        geometry = geometry_glb(stream)
        proof = hashlib.sha256(geometry).hexdigest()
        new = str(uuid.uuid5(uuid.NAMESPACE_URL, "azurerender:collision:" + proof))
        name = "project/assets/collision-geometry/" + proof[:32] + ".glb"
        metadata = _json(dict(id=new, schemaVersion=1, settings={}, dependencies=[]))
        for target, value in ((name, geometry), (name+".azmeta", metadata)):
            require(target not in files and additions.setdefault(target, value) == value,
                    "Collision payload name conflict")
        for body in references[key]:
            body["mesh"] = new
        audit[key] = dict(asset=new, source=source, path=name, bodies=len(references[key]),
                          triangles=len(stream)//36, triangleDigest=hashlib.sha256(stream).hexdigest(),
                          input=marker, output=proof, bytes=[src.stat().st_size, len(geometry)])
    require(not ids.intersection(row["asset"] for row in audit.values()), "Collision payload ID conflict")
    return scene, additions, audit
