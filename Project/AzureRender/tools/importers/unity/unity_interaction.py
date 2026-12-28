"""Project a source BoxCollider attachment onto the reference Camera viewport."""
from __future__ import annotations

import base64
from itertools import product
import struct

import numpy as np

from unity_environment import transform_matrix
from unity_mesh import position, vector
from unity_source import load_document, local


def _first(folder, model, key, size):
    entry = model["accessors"][key]
    if (entry["type"] != "VEC" + str(size) or entry["componentType"] != 5126 or entry["count"] < 1
            or entry.get("sparse")):
        raise ValueError("Expected dense animation output")
    view = model["bufferViews"][entry["bufferView"]]
    buf = model["buffers"][view.get("buffer", 0)]
    uri = buf["uri"]
    offset = entry.get("byteOffset", 0)
    if offset < 0 or offset + size*4 > view["byteLength"]:
        raise ValueError("Animation sample outside view")
    offset += view.get("byteOffset", 0)
    if offset < 0 or offset + size*4 > buf["byteLength"]:
        raise ValueError("Animation view outside buffer")
    prefix = "data:application/octet-stream;base64,"
    if uri.startswith(prefix):
        raw = base64.b64decode(uri[len(prefix):], validate=True)[offset:offset + size*4]
    else:
        path = (folder / uri).resolve()
        if path.name != uri or path.suffix != ".bin" or path.parent != folder.resolve():
            raise ValueError("Expected local animation buffer")
        with path.open("rb") as stream:
            stream.seek(offset)
            raw = stream.read(size*4)
    return struct.unpack("<" + "f"*size, raw)


def sample_joint(folder, model, animation, joint):
    """Evaluate the first frame of a rigid node chain, including pose overrides."""
    parents = {child: i for i, n in enumerate(model["nodes"]) for child in n.get("children", [])}
    tracks = {(c["target"]["node"], c["target"]["path"]): animation["samplers"][c["sampler"]]
              for c in animation["channels"]}
    result, seen = np.eye(4), set()
    while joint is not None:
        if joint in seen:
            raise ValueError("Cyclic hit volume")
        seen.add(joint)
        node = model["nodes"][joint]

        def value(key, default):
            sampler = tracks.get((joint, key))
            if sampler is None:
                return node.get(key, default)
            if sampler.get("interpolation") == "CUBICSPLINE":
                raise ValueError("Cubic hit volume requires tangent sampling")
            return _first(folder, model, sampler["output"], len(default))

        x, y, z, w = value("rotation", [0, 0, 0, 1])
        basis = [[1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
                 [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
                 [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]]
        matrix = np.eye(4)
        matrix[:3, :3] = basis @ np.diag(value("scale", [1, 1, 1]))
        matrix[:3, 3] = value("translation", [0, 0, 0])
        result = matrix @ result
        joint = parents.get(joint)
    return result


def project_box(relative, center, size, fov, aspect, near):
    if not 0 < fov < 180 or aspect <= 0 or near <= 0 or min(size) <= 0:
        raise ValueError("Invalid interaction volume or camera")
    points = np.asarray([relative @ np.r_[center+np.array(side)*size, 1.]
                         for side in product([-.5, .5], repeat=3)])
    if np.any(points[:, 2] >= -near) or not np.all(np.isfinite(points)):
        raise ValueError("Interaction box is behind the near plane")
    scale = .5 / np.tan(np.radians(fov/2))
    uv = points[:, :2] / (-points[:, 2:3]) * [scale/aspect, -scale] + .5
    lo, hi = np.maximum(0., uv.min(0)), np.minimum(1., uv.max(0))
    if np.any(lo >= hi):
        raise ValueError("Interaction box outside the camera")
    return [float(v) for v in (*lo, *(hi-lo))]


def collider_rectangles(compiler, rig, root, layer, clips, aspect):
    manager = compiler.project.root / "ProjectSettings/TagManager.asset"
    data = manager.read_text(encoding="utf-8-sig").split("\nTagManager:", 1)
    if len(data) != 2:
        raise ValueError("Expected Unity TagManager")
    index = load_document("TagManager:" + data[1])["TagManager"]["layers"].index(layer)
    colliders = [obj for obj in compiler.docs.values() if obj.kind == "BoxCollider" and
                 int(obj.data.get("m_Enabled", 1)) and
                 int(compiler.objects[local(obj.data["m_GameObject"])].data["m_Layer"]) == index]
    if len(colliders) != 1:
        raise ValueError("Expected one actor input volume")
    collider = colliders[0].data
    actor = compiler.objects[local(collider["m_GameObject"])].data["m_Name"]
    joint, = [i for i,n in enumerate(rig["nodes"]) if n.get("name") == actor]
    cameras = [obj.data for obj in compiler.docs.values() if obj.kind == "Camera"
               and int(obj.data.get("m_Enabled", 1)) and not int(obj.data.get("orthographic", 0))
               and local(obj.data.get("m_TargetTexture")) == "0"
               and int(compiler.objects[local(obj.data["m_GameObject"])].data.get("m_IsActive", 1))]
    main = [c for c in cameras if compiler.objects[local(c["m_GameObject"])].data.get("m_TagString") == "MainCamera"]
    camera, = main or cameras
    cam = compiler.owners[local(camera["m_GameObject"])]
    relative = np.linalg.solve(transform_matrix(compiler, cam), transform_matrix(compiler, root))
    rects = {}
    for name, clip in clips.items():
        pose = sample_joint(compiler.output, rig, rig["animations"][clip], joint)
        rects[name] = project_box(relative @ pose, position(collider["m_Center"]), vector(collider["m_Size"], "xyz"),
                                   float(camera["field of view"]), aspect, float(camera["near clip plane"]))
    return rects
