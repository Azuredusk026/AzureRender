"""Project authored scene transforms to the Room renderer's TRS convention."""

from functools import lru_cache
from math import asin, atan2, cos, degrees, hypot

import numpy as np

from tools.npr_room.room_eye_binding import transform_matrix


def scene_window_transforms(scene):
    @lru_cache(maxsize=None)
    def world(identity):
        if not identity:
            return np.eye(4)
        source = scene.read(identity)
        raw = source["m_LocalRotation"]
        rotation = [-raw["x"], -raw["y"], raw["z"], raw["w"]]
        length = hypot(*rotation)
        if length <= 0:
            raise ValueError(f"Invalid window hierarchy rotation: {identity}")
        position = source["m_LocalPosition"]
        scale = source["m_LocalScale"]
        local = transform_matrix({"rotation": [value / length for value in rotation],
                                  "translation": [position["x"], position["y"], -position["z"]],
                                  "scale": [scale[axis] for axis in "xyz"]})
        return world(source["m_Father"]["fileID"]) @ local
    return world


def scene_instance(matrix):
    scale = np.linalg.norm(matrix[:3, :3], axis=0)
    if min(scale) <= 0:
        raise ValueError("A window instance has singular scale")
    rotation = matrix[:3, :3] / scale
    if (np.linalg.det(rotation) <= 0 or not np.allclose(rotation.T @ rotation, np.eye(3), atol=1e-6)):
        raise ValueError("A window instance requires its unflattened transform hierarchy")
    sy = float(np.clip(rotation[0, 2], -1, 1))
    y = asin(sy)
    if abs(cos(y)) <= 1e-7:
        x, z = np.sign(sy) * atan2(rotation[1, 0], rotation[1, 1]), 0
    else:
        x, z = atan2(-rotation[1, 2], rotation[2, 2]), atan2(-rotation[0, 1], rotation[0, 0])
    return {"translation": matrix[:3, 3].tolist(), "rotation": [degrees(v) for v in (x, y, z)],
            "scale": scale.tolist()}
