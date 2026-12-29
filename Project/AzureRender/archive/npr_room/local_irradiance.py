"""Bake a compact radial diffuse contribution into a uniform quadratic grid."""

import math
import struct

import numpy as np


HEADER = struct.Struct("<8s4f3I")
MAX_CELLS = 1 << 20


def local_grid(raw, *, center, radius, color, origin, shape, step):
    """Add a C1 radial field to RGB constants, retaining the source directional terms."""
    if (len(shape) != 3 or any(type(i) is not int or i < 2 for i in shape)
            or math.prod(shape) > MAX_CELLS):
        raise ValueError("Invalid target dimensions")
    if (any(len(v) != 3 for v in (center, color, origin))
            or not all(type(v) in (int, float) and math.isfinite(v)
                       for v in (*center, *color, *origin, step, radius))
            or step <= 0 or radius <= 0 or min(color) < 0):
        raise ValueError("Invalid bounds or irradiance")
    if any(c-radius < o or c+radius > o+step*(size-1)
           for c, o, size in zip(center, origin, shape)):
        raise ValueError("Target grid clips the radial field")
    if len(raw) < HEADER.size:
        raise ValueError("Missing irradiance header")
    magic, x, y, z, spacing, nx, ny, nz = HEADER.unpack_from(raw)
    if (magic != b"AZIV0002" or min(nx, ny, nz) < 1 or nx*ny*nz > MAX_CELLS
            or not np.isfinite([x, y, z, spacing]).all() or spacing <= 0
            or len(raw) != HEADER.size + nx*ny*nz*128):
        raise ValueError("Expected a complete quadratic grid")
    cells = np.frombuffer(raw, dtype="<f4", offset=HEADER.size).reshape(-1, 32)
    if not np.isfinite(cells).all() or cells[0, 27] != 1 or not np.all(cells == cells[0]):
        raise ValueError("Expected a fully valid uniform source")
    i, j, k = shape
    grid = np.broadcast_to(cells[0], (k, j, i, 32)).copy()
    distance2 = 0.
    for axis, c, o in zip(np.ogrid[:k, :j, :i], center[::-1], origin[::-1]):
        distance2 = distance2 + ((axis*step+o-c)/radius)**2
    factor = np.maximum(1-distance2, 0)**2
    if not factor.any():
        raise ValueError("No samples inside the radial field")
    for offset, value in zip((3, 11, 19), color):
        grid[..., offset] += factor*value
    if not np.isfinite(grid).all():
        raise ValueError("Irradiance outside representable range")
    return HEADER.pack(magic, *origin, step, *shape)+grid.tobytes()
