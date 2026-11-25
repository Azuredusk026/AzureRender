"""Crop a centered perspective fog capture to a narrower viewport at unchanged vertical FOV."""
import argparse
import copy
import json
from pathlib import Path
import struct
from tempfile import TemporaryDirectory

import numpy as np


HEADER = struct.Struct("<8s3I")


def extent(size):
    if not isinstance(size, (list, tuple)) or len(size) != 2 or any(type(n) is not int or n <= 0 for n in size):
        raise ValueError("Expected positive integer viewport dimensions")
    return tuple(size)


def crop_view(data, binding, target_extent, asset):
    if len(data) < HEADER.size:
        raise ValueError("Truncated fog volume")
    magic, nx, ny, nz = HEADER.unpack_from(data)
    count = nx * ny * nz
    if (magic != b"AZFOG001" or not all(1 <= n <= 256 for n in (nx, ny, nz))
            or count * 8 > 64 * 1024**2 or len(data) != HEADER.size + count * 8):
        raise ValueError("Invalid AZFOG001 volume")
    source = np.frombuffer(data, "<f2", offset=HEADER.size).reshape(nz, ny, nx, 4)
    if not np.isfinite(source).all() or np.any(source < 0) or np.any(source[..., 3] > 1):
        raise ValueError("Invalid fog scattering or transmittance")
    projection = binding["projection"]
    camera = binding["captureView"]
    if (camera.get("projection") != "perspective" or camera.get("projectionOffset", [0, 0]) != [0, 0]
            or projection.get("pixelCenterOffset", .5) != .5 or projection.get("jitterRadius", 0) != 0):
        raise ValueError("Expected a centered, unjittered perspective capture")
    sw, sh = extent(projection["extent"])
    tw, th = extent(target_extent)
    if tw * sh > sw * th:
        raise ValueError("The requested horizontal field extends beyond the captured rays")
    result = copy.deepcopy(binding)
    result["projection"]["extent"] = [tw, th]
    result["asset"] = asset
    if tw * sh == sw * th:
        return data, result

    ratio = (tw * sh) / (sw * th)
    # A centered perspective ray at fixed vertical FOV scales horizontally with aspect.
    positions = (np.arange(nx) + .5 - nx * .5) * ratio + nx * .5 - .5
    left = np.floor(positions).astype(int)
    right = np.minimum(left + 1, nx - 1)
    amount = (positions - left).astype("<f4")[:, None]
    output = np.empty_like(source)
    for z in range(nz):
        layer = source[z].astype("<f4")
        output[z] = layer[:, left] * (1 - amount) + layer[:, right] * amount
    return data[:HEADER.size] + output.tobytes(), result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("volume", type=Path)
    parser.add_argument("binding", type=Path, help="JSON viewFog binding")
    parser.add_argument("destination", type=Path, help="New directory for the volume and binding")
    parser.add_argument("width", type=int)
    parser.add_argument("height", type=int)
    args = parser.parse_args()
    if args.destination.exists():
        parser.error("Choose a new destination directory")
    data, binding = crop_view(args.volume.read_bytes(), json.loads(args.binding.read_bytes()),
                              (args.width, args.height), "assets:/cropped.azfog")
    with TemporaryDirectory(dir=args.destination.parent) as temp:
        staged = Path(temp) / "fog"
        staged.mkdir()
        (staged / "cropped.azfog").write_bytes(data)
        (staged / "viewFog.json").write_text(json.dumps(binding, indent=2), encoding="utf8")
        staged.rename(args.destination)
