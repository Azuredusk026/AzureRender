"""Project the mounted mesh at the playable character's reported glTF clip time."""
from pathlib import Path
import sys

import numpy as np

from measure_headset import mesh, raster

sys.path.insert(0, str(Path(__file__).resolve().parents[6] / "tools"))
from build_face_sdf import parse_glb
from retarget_animation import trs_matrix


def joint_pose(character, node_name, clip, time):
    doc, binary = parse_glb(character)

    def read(number):
        acc = doc["accessors"][number]
        view = doc["bufferViews"][acc["bufferView"]]
        if acc["componentType"] != 5126 or view["buffer"] != 0:
            raise ValueError("Expected embedded float animation samples")
        dim = {"SCALAR": 1, "VEC3": 3, "VEC4": 4}[acc["type"]]
        return np.ndarray((acc["count"], dim), dtype="<f4", buffer=binary,
                          offset=acc.get("byteOffset", 0) + view.get("byteOffset", 0),
                          strides=(view.get("byteStride", dim*4), 4)).astype(float)

    nodes = doc["nodes"]
    index, = [i for i, n in enumerate(nodes) if n.get("name") == node_name]
    parents = {child: i for i, n in enumerate(nodes) for child in n.get("children", [])}
    chain = []
    while index is not None:
        chain.append(index)
        index = parents.get(index)
    animation = doc["animations"][clip]
    for channel in animation["channels"]:
        target = channel["target"]
        if target["node"] not in chain or target["path"] == "weights":
            continue
        sampler = animation["samplers"][channel["sampler"]]
        if sampler.get("interpolation", "LINEAR") != "LINEAR":
            raise ValueError("Expected linear TRS tracks in the registered playable clip")
        times = read(sampler["input"])[:, 0]
        values = read(sampler["output"])
        right = min(int(np.searchsorted(times, time, side="right")), len(times)-1)
        left = max(0, right-1)
        weight = np.clip((time-times[left])/(times[right]-times[left]), 0, 1) if left != right else 0
        a, b = values[left], values[right]
        if target["path"] == "rotation":
            dot = np.dot(a, b)
            if dot < 0:
                b, dot = -b, -dot
            if dot < .9995:
                angle = np.arccos(np.clip(dot, -1, 1))
                value = (a*np.sin((1-weight)*angle) + b*np.sin(weight*angle))/np.sin(angle)
            else:
                value = a*(1-weight) + b*weight
            value = value/np.linalg.norm(value)
        else:
            value = a*(1-weight) + b*weight
        nodes[target["node"]][target["path"]] = value
    world = np.eye(4)
    for i in reversed(chain):
        node = nodes[i]
        world = world @ trs_matrix([node.get("translation", [0]*3), node.get("rotation", [0,0,0,1]),
                                    node.get("scale", [1]*3)])
    return world


def project(character, geometry, camera, clip, time, local):
    points, triangles = mesh(geometry)
    def matrix(key):
        return np.array([[camera[key][f"m{i}{j}"] for j in range(4)] for i in range(4)])

    vp = matrix("projection") @ matrix("worldToCamera") @ np.diag([1,1,-1,1])
    transform = vp @ joint_pose(character, "Character_Head", clip, time) @ trs_matrix(
        [local["translation"], local["rotation"], local["scale"]])
    distance, _ = raster(points, triangles, np.ones(len(points), np.uint8), transform, camera["width"], camera["height"])
    return np.isfinite(distance)


def contrast(directory, camera, geometry, clip, last_time, local):
    from measure_headset import image
    rows = {}
    for label, suffix, time in (("first", "-first", 0), ("fourth", "", last_time)):
        projection = project(directory/"face.glb", geometry, camera, clip, time, local)
        before = image(directory/("base" + suffix + ".png"))
        after = image(directory/("candidate" + suffix + ".png"))
        changed = np.abs(after-before).max(2) > 4
        rows[label] = {"time": time, "projected": int(projection.sum()),
                       "changedAbove4": int(changed.sum()), "changedInProjection": int((changed & projection).sum())}
    return rows
