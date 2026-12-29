"""Bake a linear irradiance grid from two opposite samples of a quadratic field."""
import argparse
import math
import os
from pathlib import Path
import struct
import tempfile

import numpy as np


HEADER = struct.Struct('<8s4f3I')
MAX_CELLS = 1 << 20
LIGHT_WEIGHTS = np.array([0.039682, 0.458022, 0.006097])


def project(data, to_light, light_rgb, ceiling=None, *, bright_to_white=0):
    if len(data) < HEADER.size:
        raise ValueError('Truncated irradiance header')
    magic, x, y, z, spacing, nx, ny, nz = HEADER.unpack_from(data)
    count = nx * ny * nz
    if (magic != b'AZIV0002' or not 0 < count <= MAX_CELLS or spacing <= 0
            or not all(math.isfinite(value) for value in (x, y, z, spacing))
            or len(data) != HEADER.size + count * 128):
        raise ValueError('Expected a complete quadratic irradiance grid')
    with np.errstate(over='ignore'):
        extent = np.array([x, y, z], dtype='<f4') + np.float32(spacing) * np.array(
            [nx - 1, ny - 1, nz - 1], dtype='<f4')
    if not np.isfinite(extent).all():
        raise ValueError('Grid extends beyond float32 world coordinates')
    direction = np.asarray(to_light, dtype=float)
    radiance = np.asarray(light_rgb, dtype=float)
    if (direction.shape != (3,) or not np.isclose(np.linalg.norm(direction), 1, atol=1e-5)
            or radiance.shape != (3,) or not np.isfinite(radiance).all()
            or np.any(radiance < 0) or np.any(radiance > np.finfo(np.float32).max)):
        raise ValueError('Expected a unit direction and nonnegative linear light RGB')
    if ceiling is not None and (not math.isfinite(ceiling) or ceiling < 0):
        raise ValueError('Light ceiling must be finite and nonnegative')
    if (type(bright_to_white) not in (int, float) or not math.isfinite(bright_to_white)
            or not 0 <= bright_to_white <= 1):
        raise ValueError('Bright endpoint mix must be between zero and one')
    cells = np.frombuffer(data, dtype='<f4', offset=HEADER.size).reshape(count, 32)
    result = np.zeros((count, 16), dtype='<f4')
    main_direction = direction * (radiance @ LIGHT_WEIGHTS)
    for first in range(0, count, 4096):
        source = cells[first:first + 4096]
        if (not np.isfinite(source).all() or np.any(source[:, 27] < 0)
                or np.any(source[:, 27] > 1) or np.any(source[:, 28:] != 0)):
            raise ValueError('Invalid coefficients, validity weight or reserved bytes')
        packed = source[:, :24].astype(float).reshape(-1, 3, 8)
        linear = packed[:, :, :3]
        axis = linear.mean(axis=1, dtype=np.float32) + main_direction
        length = np.linalg.norm(axis, axis=1, keepdims=True)
        axis = np.divide(axis, length, out=np.zeros_like(axis), where=length >= 0.001)
        qx, qy, qz = (axis * 0.666666).T
        terms = np.stack((qx*qy, qy*qz, qz*qz, qx*qz), axis=1)
        even = packed[:, :, 3] + np.einsum('nct,nt->nc', packed[:, :, 4:], terms)
        even += source[:, 24:27] * (qx*qx - qy*qy)[:, None]
        odd = np.einsum('nct,nt->nc', linear, axis * 0.666666)
        bright, dark = even + odd, np.clip(even - odd, 0, 1)
        if ceiling is not None:
            bright = np.minimum(bright + radiance, ceiling) - radiance
        if bright_to_white:
            total = np.maximum(bright + radiance, 0)
            bright = total + (1 - total) * bright_to_white - radiance
        target = result[first:first + len(source)]
        coefficients = target[:, :12].reshape(-1, 3, 4)
        with np.errstate(over='ignore'):
            coefficients[:, :, :3] = (0.5 * (bright - dark))[:, :, None] * axis[:, None, :]
            coefficients[:, :, 3] = 0.5 * (bright + dark)
        if not np.isfinite(coefficients).all():
            raise ValueError('Projected coefficient exceeds float32 range')
        target[:, 12] = source[:, 27]
    return b'AZIV0001' + data[8:HEADER.size] + result.tobytes()


def convert(source, output, direction, radiance, ceiling, *, bright_to_white=0):
    if output.is_symlink():
        raise ValueError('Choose a new .aziv output path')
    source, output = source.resolve(), output.resolve()
    if output == source or output.exists() or output.suffix.lower() != '.aziv':
        raise ValueError('Choose a new .aziv output path')
    if source.stat().st_size > HEADER.size + MAX_CELLS * 128:
        raise ValueError('Grid exceeds the supported cell count')
    data = project(source.read_bytes(), direction, radiance, ceiling, bright_to_white=bright_to_white)
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        candidate = Path(staging) / output.name
        candidate.write_bytes(data)
        os.link(candidate, output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--input', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    parser.add_argument('--to-light', nargs=3, required=True, type=float)
    parser.add_argument('--light-rgb', nargs=3, required=True, type=float)
    parser.add_argument('--light-ceiling', type=float)
    parser.add_argument('--bright-to-white', type=float, default=0)
    args = parser.parse_args()
    convert(args.input, args.output, args.to_light, args.light_rgb, args.light_ceiling,
            bright_to_white=args.bright_to_white)
