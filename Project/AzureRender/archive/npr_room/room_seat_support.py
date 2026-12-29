"""Measure vertical contacts against the drawn Room support geometry."""

import numpy as np

from tools.build_face_sdf import parse_glb
from tools.npr_room.room_eye_binding import accessor_rows


def load_triangles(path):
    doc, binary = parse_glb(path)
    mesh, = doc["meshes"]
    primitive, = mesh["primitives"]
    if primitive.get("mode", 4) != 4:
        raise ValueError("Expected a triangular support surface")
    position = accessor_rows(doc, binary, primitive["attributes"]["POSITION"], 3, "<f4")
    accessor = primitive["indices"]
    dtype = {5121: "u1", 5123: "<u2", 5125: "<u4"}[doc["accessors"][accessor]["componentType"]]
    indices = accessor_rows(doc, binary, accessor, 1, dtype).reshape(-1, 3)
    return position[indices].astype(float)


def vertical_heights(triangles, transform, samples, height_range):
    """Return the upper supporting triangle hit under each horizontal sample."""
    model = np.asarray(transform).reshape(4, 4, order="F")
    world = triangles @ model[:3, :3].T + model[:3, 3]
    minimum, maximum = height_range
    height = world[:, :, 1]
    world = world[(height.min(axis=1) >= minimum) & (height.max(axis=1) <= maximum)]
    a, b, c = world.transpose(1, 0, 2)
    first = a - c
    second = b - c
    area = first[:, 0] * second[:, 2] - second[:, 0] * first[:, 2]
    valid = np.abs(area) > 1e-10
    a, b, c, first, second, area = (item[valid] for item in (a, b, c, first, second, area))
    result = []
    for sample in samples:
        relative = sample - c
        u = (relative[:, 0] * second[:, 2] - second[:, 0] * relative[:, 2]) / area
        v = (first[:, 0] * relative[:, 2] - relative[:, 0] * first[:, 2]) / area
        w = 1 - u - v
        hits = (u >= -1e-7) & (v >= -1e-7) & (w >= -1e-7)
        y = u[hits] * a[hits, 1] + v[hits] * b[hits, 1] + w[hits] * c[hits, 1]
        result.append(float(y.max()) if len(y) else None)
    return result
