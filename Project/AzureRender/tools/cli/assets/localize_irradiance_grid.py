"""Restrict a spatially uniform irradiance grid to a box with a one-cell fade."""
import argparse
import math
from pathlib import Path

import numpy as np

if not __package__:
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
    __package__ = "cli.assets"

from .build_directional_ambient import HEADER, MAX_CELLS


def localize(data, lower, upper, spacing):
    if len(data) < HEADER.size:
        raise ValueError("Truncated irradiance header")
    magic, x, y, z, old_step, nx, ny, nz = HEADER.unpack_from(data)
    layouts = {b"AZIV0001": (16, 12), b"AZIV0002": (32, 27)}
    if magic not in layouts:
        raise ValueError("Unsupported irradiance basis")
    words, weight = layouts[magic]
    count = nx * ny * nz
    if not 0 < count <= MAX_CELLS or len(data) != HEADER.size + count * words * 4:
        raise ValueError("Invalid source grid size")
    cells = np.frombuffer(data, "<f4", offset=HEADER.size).reshape(count, words)
    cell = cells[0]
    if (not np.isfinite(cell).all() or not 0 <= cell[weight] <= 1 or np.any(cell[weight + 1:] != 0)
            or not np.all(cells == cell)):
        raise ValueError("Expected spatially uniform, valid source samples")

    lo = np.asarray(lower, dtype=float)
    hi = np.asarray(upper, dtype=float)
    if (lo.shape != (3,) or hi.shape != (3,) or not np.isfinite([lo, hi]).all() or np.any(lo >= hi)
            or not math.isfinite(spacing) or spacing <= 0 or not 0 < old_step < math.inf):
        raise ValueError("Expected finite ordered bounds and positive spacing")
    with np.errstate(over="ignore", under="ignore", invalid="ignore", divide="ignore"):
        step = float(np.float32(spacing))
        first = np.floor(lo / step) - 1
        last = np.ceil(hi / step) + 1
        extent = last - first + 1
        origin = np.asarray(first * step, dtype="<f4")
        source_min = np.array([x, y, z])
        source_max = source_min + old_step * (np.array([nx, ny, nz]) - 1)
    if (not 0 < step < math.inf or not np.isfinite([first, last, extent, origin, source_max]).all()
            or np.any(extent < 3) or math.prod(int(v) for v in extent) > MAX_CELLS):
        raise ValueError("Localized grid exceeds the supported dimensions")
    size = tuple(int(v) for v in extent)
    far = origin.astype(float) + step * (extent - 1)
    if not np.all(np.isfinite(far)) or np.any(far > np.finfo(np.float32).max):
        raise ValueError("Localized grid exceeds float32 coordinates")
    if np.any(origin < source_min) or np.any(far > source_max):
        raise ValueError("The localized field must be contained in its source grid")
    # The file stores X-contiguous cells. The outer shell has zero contribution.
    output = np.broadcast_to(cell, (*size[::-1], words)).copy()
    output[..., weight] = 0
    output[1:-1, 1:-1, 1:-1, weight] = cell[weight]
    return HEADER.pack(magic, *origin, step, *size) + output.tobytes()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--lower", type=float, nargs=3, required=True)
    parser.add_argument("--upper", type=float, nargs=3, required=True)
    parser.add_argument("--spacing", type=float, required=True)
    args = parser.parse_args()
    content = localize(args.source.read_bytes(), args.lower, args.upper, args.spacing)
    with args.output.open("xb") as target:
        target.write(content)
