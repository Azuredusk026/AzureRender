"""Bind a staged rigid accessory to an existing skin joint without adding a skeleton node."""
import argparse
import base64
import copy
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

from .build_face_sdf import parse_glb, write_glb
from .retarget_animation import trs_matrix


def bind_vectors(semantic, values, matrix):
    vectors = np.asarray(values, dtype=float)
    if not np.isfinite(vectors).all():
        raise ValueError(f"Non-finite attachment {semantic}")
    linear = matrix[:3, :3]
    if semantic == "POSITION":
        return vectors @ linear.T + matrix[:3, 3]
    if semantic == "NORMAL":
        transformed = vectors @ np.linalg.inv(linear)
    elif semantic == "TANGENT":
        transformed = vectors[:, :3] @ linear.T
    else:
        raise ValueError(f"Unknown vertex direction: {semantic}")
    lengths = np.linalg.norm(transformed, axis=1, keepdims=True)
    transformed /= np.where(lengths > 0, lengths, 1)
    if semantic == "TANGENT":
        return np.column_stack((transformed, vectors[:, 3]))
    return transformed


def bind(document, binary, directory, name):
    doc = copy.deepcopy(document)
    nodes = doc["nodes"]
    child_id = len(nodes)-1
    child = nodes[child_id]
    if child.get("name") != name or "mesh" not in child or child.get("children") or "skin" in child:
        raise ValueError("Expected the newly staged, terminal rigid mesh node")
    parents = [i for i, n in enumerate(nodes) if child_id in n.get("children", [])]
    if len(parents) != 1 or len(doc.get("skins", [])) != 1:
        raise ValueError("Expected one parent in a single-skin character")
    parent_id, = parents
    parent = nodes[parent_id]
    skin, = doc["skins"]
    joint = skin["joints"].index(parent_id)
    if joint > 65535:
        raise ValueError("Joint index exceeds the glTF unsigned-short palette")
    if (child_id in skin["joints"] or skin.get("skeleton") == child_id
            or any(child_id in sc.get("nodes", []) for sc in doc.get("scenes", []))
            or any(channel["target"].get("node") == child_id for clip in doc.get("animations", [])
                   for channel in clip["channels"])):
        raise ValueError("The attachment has independent scene, skin or animation references")
    if "mesh" in parent and (parent.get("skin") != 0 or "weights" in parent):
        raise ValueError("The joint already owns an incompatible mesh")
    if doc["buffers"][0].get("uri"):
        raise ValueError("Expected an embedded character buffer")
    payload = bytearray(binary[:doc["buffers"][0]["byteLength"]])
    buffers = {0: binary}

    def floats(index, layout, width):
        acc = doc["accessors"][index]
        if acc["componentType"] != 5126 or acc["type"] != layout or "sparse" in acc:
            raise ValueError(f"Expected a dense float {layout} accessor")
        view = doc["bufferViews"][acc["bufferView"]]
        buffer = view["buffer"]
        if buffer not in buffers:
            uri = doc["buffers"][buffer]["uri"]
            if uri.startswith("data:application/octet-stream;base64,"):
                buffers[buffer] = base64.b64decode(uri.split(",", 1)[1], validate=True)
            else:
                path = (directory / uri).resolve(strict=True)
                if not path.is_relative_to(directory.resolve()):
                    raise ValueError("Accessory buffer escapes its model directory")
                buffers[buffer] = path.read_bytes()
        return np.ndarray((acc["count"], width), dtype="<f4", buffer=buffers[buffer],
                          offset=view.get("byteOffset", 0)+acc.get("byteOffset", 0),
                          strides=(view.get("byteStride", 4*width), 4))

    def append(values, component, layout):
        array = np.asarray(values, dtype="<f4" if component == 5126 else "<u2")
        payload.extend(bytes(-len(payload) % 4))
        view = {"buffer": 0, "byteOffset": len(payload), "byteLength": array.nbytes, "target": 34962}
        payload.extend(array.tobytes())
        acc = {"bufferView": len(doc["bufferViews"]), "componentType": component, "type": layout, "count": len(array)}
        doc["bufferViews"].append(view)
        doc["accessors"].append(acc)
        return len(doc["accessors"])-1

    inverse_bind = (floats(skin["inverseBindMatrices"], "MAT4", 16)[joint].reshape(4, 4).T
                    if "inverseBindMatrices" in skin else np.eye(4))
    local = (np.array(child["matrix"]).reshape(4, 4).T if "matrix" in child else
             trs_matrix([child.get("translation", [0]*3), child.get("rotation", [0,0,0,1]), child.get("scale", [1]*3)]))
    to_bind = np.linalg.solve(inverse_bind, local)
    if not np.isfinite(to_bind).all() or np.linalg.det(to_bind[:3, :3]) <= 0:
        raise ValueError("Expected an orientation-preserving mount transform")
    primitives = copy.deepcopy(doc["meshes"][child["mesh"]]["primitives"])
    for primitive in primitives:
        attributes = primitive["attributes"]
        if primitive.get("targets") or "JOINTS_0" in attributes or "WEIGHTS_0" in attributes:
            raise ValueError("Expected rigid accessory primitives")
        for semantic, layout, width in (("POSITION", "VEC3", 3), ("NORMAL", "VEC3", 3), ("TANGENT", "VEC4", 4)):
            if semantic in attributes:
                values = bind_vectors(semantic, floats(attributes[semantic], layout, width), to_bind)
                target = append(values, 5126, layout)
                attributes[semantic] = target
                if semantic == "POSITION":
                    doc["accessors"][target].update(min=values.astype("<f4").min(0).tolist(),
                                                     max=values.astype("<f4").max(0).tolist())
        count = doc["accessors"][attributes["POSITION"]]["count"]
        joints = np.zeros((count, 4), dtype="<u2")
        weights = np.zeros((count, 4), dtype="<f4")
        joints[:, 0] = joint
        weights[:, 0] = 1
        attributes["JOINTS_0"] = append(joints, 5123, "VEC4")
        attributes["WEIGHTS_0"] = append(weights, 5126, "VEC4")

    if "mesh" in parent:
        existing = doc["meshes"][parent["mesh"]]["primitives"]
        if any(p.get("targets") for p in existing):
            raise ValueError("The joint carrier contains morph targets")
        primitives = copy.deepcopy(existing) + primitives
    if any(i != child_id and n.get("mesh") == child["mesh"] for i, n in enumerate(nodes)):
        raise ValueError("Accessory geometry is shared with another node")
    doc["meshes"][child["mesh"]]["primitives"] = primitives
    parent.update(mesh=child["mesh"], skin=0)
    parent["children"].remove(child_id)
    if not parent["children"]:
        del parent["children"]
    nodes.pop()
    doc["buffers"][0]["byteLength"] = len(payload)
    return doc, bytes(payload)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("model", type=Path)
    parser.add_argument("name")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if (args.output.suffix.lower() != ".glb" or args.output.exists()
            or args.output.resolve().parent != args.model.resolve().parent):
        parser.error("Choose a new output beside the staged model to preserve its buffer references")
    result, payload = bind(*parse_glb(args.model), args.model.parent, args.name)
    with TemporaryDirectory(dir=args.output.parent) as temporary:
        file = Path(temporary)/"bound.glb"
        write_glb(file, result, payload)
        file.rename(args.output)
