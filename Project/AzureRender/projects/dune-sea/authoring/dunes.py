"""World-space dune ridges shared by collision and shading. Units are metres."""
from __future__ import annotations

import numpy as np

from binary_gltf import accessor, encode

SPACING = .75
RADIUS = 168
SPAWN = (0., 9.)


def relief(x, z):
    # A dune has an elongated arc, a broad windward face and a steeper slip
    # face. Vary the direction, curvature and asymmetry to break up repeats.
    def ridge(cx, cz, angle, length, wind, slip, rise, curve):
        a = np.deg2rad(angle)
        u = (x - cx) * np.cos(a) + (z - cz) * np.sin(a)
        v = (z - cz) * np.cos(a) - (x - cx) * np.sin(a)
        v += curve * u * u / length + .45 * np.sin(.27 * u + angle)
        distance = np.sqrt(v * v + .42) - np.sqrt(.42)
        shoulder = np.where(v > 0, wind, slip)
        return rise * np.exp(-(u / length) ** 2 - (distance / shoulder) ** 1.38)

    y = .61 * np.sin(.112 * x + .043 * z) + .39 * np.sin(.08 * x - .123 * z)
    y += .17 * np.sin(.34 * z + .12 * x + .77 * np.cos(x * .19))
    # First crest, central saddle and flanking spurs.
    y += ridge(2, -3, -18, 21, 15, 7.6, 4.6, -.28)
    y += ridge(-19, -9, -48, 17, 10, 8, 4.9, .35)
    y += ridge(20, 8, 43, 21, 13, 9, 5.4, -.32)
    y += ridge(-23, 17, -3, 22, 14, 10, 6.4, .33)
    y += ridge(5, 35, -31, 27, 16, 12, 6.9, -.48)
    y += ridge(-11, -38, 26, 27, 17, 11, 7.8, .28)
    y += ridge(21, -29, -38, 22, 14, 10, 6.6, -.47)
    # A broken skyline surrounds the traversable basin.
    for i in range(11):
        angle = (i + .19) * 2 * np.pi / 11
        d = 64 + 8 * np.sin(3 * angle)
        y += ridge(np.cos(angle) * d, np.sin(angle) * d, 23 + 43 * np.sin(i * 2.3),
                   24 + 4 * np.cos(i), 21, 15, 9 + 3 * np.cos(3 * angle), .35 * np.cos(i * 1.8))
    return y


def build() -> bytes:
    axis = np.arange(-RADIUS, RADIUS + SPACING, SPACING)
    x, z = np.meshgrid(axis, axis)
    y = relief(x, z) - relief(*SPAWN)
    dz, dx = np.gradient(y, SPACING)
    # Collision follows the two triangles, whose steepest face can be steeper
    # than the averaged normals used by the renderer.
    sx, sz = np.diff(y, axis=1) / SPACING, np.diff(y, axis=0) / SPACING
    grade = np.maximum(np.hypot(sx[:-1], sz[:, :-1]), np.hypot(sx[1:], sz[:, 1:]))
    inside = (axis[:-1] <= 64) & (axis[1:] >= -64)
    maximum = grade[np.ix_(inside, inside)].max()
    if maximum >= np.tan(np.deg2rad(42)):
        raise ValueError(f"Unwalkable grade {maximum:.3f} inside the course")
    p = np.stack((x, y, z), axis=-1).reshape(-1, 3)
    n = np.stack((-dx, np.ones_like(z), -dz), axis=-1).reshape(-1, 3)
    n /= np.linalg.norm(n, axis=1, keepdims=True)
    size = len(axis)
    a = np.arange(size * size, dtype="<u4").reshape(size, size)[:-1, :-1]
    triangles = np.stack((a, a + size, a + 1, a + 1, a + size, a + size + 1), axis=-1)
    data = bytearray()
    doc = dict(asset=dict(version="2.0", generator="AzureRender dune-sea"),
               scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)], accessors=[], bufferViews=[])
    attrs = dict(POSITION=accessor(doc, data, p.astype("<f4"), True),
                 NORMAL=accessor(doc, data, n.astype("<f4")))
    indices = accessor(doc, data, triangles.reshape(-1, 1))
    doc["meshes"] = [dict(primitives=[dict(attributes=attrs, indices=indices)])]
    print(f"Bed {size} x {size}, max grade {maximum:.3f}")
    return encode(doc, data)
