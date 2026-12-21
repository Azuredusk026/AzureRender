"""Verify a local post-processing trace and derive a portable, image-free LUT input profile."""
from copy import deepcopy
from pathlib import Path
import struct

import numpy as np

from .atrium_lighting_profile import digest, read, require


PROGRAM = "91f1634989e86fc383a6d2474280d2f2465ef503e639c56e45580e0bb7da8077"
TABLE = "266d3041215d9b50e570a42a8d36241d217c3ffc6bc3b68b8a1a8f9009b00a11"
CONSTANTS = ("f6ba28e0d54d2dd7dd26e76f6cad4963dacd09813e703ac39db4b9aefe3aa765",
             "d9044989f8b693abd46e149a7057079273471090f634df9dfccbae19fa8d5d77")
RESOURCES = {
    16349: (2560, 1440, "R16G16B16A16_FLOAT", "0dc2fbd314f20afdce56e21d63635dd10dd931b22df82b8497422103cf8ede26"),
    15861: (1280, 720, "R11G11B10_FLOAT", "eb34d8c18c49a36d9d0829a31c67b78100814cc8d4af2a058c58d53b795f525a"),
    15724: (1024, 32, "R16G16B16A16_FLOAT", "8a88e41a1e22fc656136d6a90e118b452ca638169bce8aed767d7152da8d0809"),
    15929: (2560, 1440, "R8G8B8A8_UNORM", "1290f9e1734c838ebb5457466bb62d62d59989bd956b169e18e6947bde752771"),
}


def coefficients(cb):
    require(cb.shape == (29, 4) and np.isfinite(cb).all()
            and tuple(cb[1]) == (.5, .5, 0, 0) and tuple(cb[2, 1:]) == (1, 1, 0)
            and 0 <= cb[2, 0] <= 1 and 0 <= cb[24, 0] <= 1
            and np.all((0 <= cb[4, :3]) & (cb[4, :3] <= 1)),
            "Unsupported lens centre, exponent, tint or detail gain")
    # This trace has unit exponents and no aspect override. Expand its RGB interpolation.
    falloff = float(cb[2, 0]) ** 2 * (1 - cb[4, :3].astype(float))
    return dict(schemaVersion=1, radialFalloff=falloff.tolist(), sharpness=float(cb[24, 0]))


def inspect(folder):
    root = Path(folder)
    receipt = read(root / "receipt.json")
    require(receipt["frame"] == 3534 and receipt["status"] == "passed"
            and not receipt.get("warnings"), "Incomplete lens replay")
    event = receipt["events"]["11393"]
    ps = event["stages"]["11393-ps"]
    require(ps["binary"] == PROGRAM and event["targets"] == ["ResourceId::15929"],
            "Unexpected lens program or display target")
    for slot, key in enumerate(RESOURCES):
        width, height, fmt, sha = RESOURCES[key]
        if key != 15929:
            require(ps["resources"][str(slot)] == [str(key), fmt, width, height, 1],
                    "Unexpected lens source binding")
        item = event["inputs"][str(key)]
        file = root / f"input-{key}.bin"
        length = width * height * (8 if fmt == "R16G16B16A16_FLOAT" else 4)
        require(item == [width, height, fmt, [file.name, length, sha]]
                and file.stat().st_size == length and digest(file) == sha, "Stale lens attachment")
    for slot, sha in enumerate(CONSTANTS):
        file = root / f"11393-ps{slot}.cb"
        require(ps["buffers"][str(slot)] == [file.name, (28 + slot) * 16, sha] and digest(file) == sha,
                "Lens constant block mismatch")
    return np.fromfile(root / "11393-ps1.cb", "<f4").reshape(29, 4)


def apply(scene, project, folder):
    cb = inspect(folder)
    require(digest(Path(project) / "native-gi/captured-3534.azlut") == TABLE, "Unexpected grade resource")
    result = deepcopy(scene)
    settings = result["renderSettings"]
    lut = settings["gradeLut"]
    require(lut.get("schemaVersion") == 1 and lut.get("asset") == "gi:/captured-3534.azlut"
            and "inputFilter" not in lut and settings.get("lensDispersion") == [.004, .006],
            "Expected an unfiltered LUT with the source lens dispersion")
    lut["inputFilter"] = coefficients(cb)
    return result


def detail(center, adjacent, gain):
    low, high = adjacent.min(axis=1), adjacent.max(axis=1)
    bound = np.maximum(-.25 * low / high.clip(1.e-7), -.25 * (1 - high) / (1 - low).clip(1.e-7))
    weight = bound.max(axis=1).clip(-.1875, 0) * gain
    luma = np.array([.25, .5, .25])
    value, taps = center @ luma, adjacent @ luma
    span = np.maximum(taps.max(axis=1), value) - np.minimum(taps.min(axis=1), value)
    weight *= 1 - .5 * np.clip(abs(taps.mean(axis=1) - value) / span.clip(1.e-6), 0, 1)
    return (center + adjacent.sum(axis=1) * weight[:, None]) / (1 + 4 * weight[:, None])


def sample(image, xy):
    x, y = xy.T
    i, j = np.floor(x).astype(int), np.floor(y).astype(int)
    u, v = (x - i)[:, None], (y - j)[:, None]

    def at(px, py):
        return image[py.clip(0, image.shape[0] - 1), px.clip(0, image.shape[1] - 1), :3].astype(float)

    return ((1 - u) * at(i, j) + u * at(i + 1, j)) * (1 - v) + (
        (1 - u) * at(i, j + 1) + u * at(i + 1, j + 1)) * v


def unpack(values):
    # Each unsigned floating channel shares the half exponent and has no sign bit.
    return np.stack([(((values >> shift) & ((1 << width) - 1)) << (15 - width)).astype("<u2").view("<f2")
                     for shift, width in [(0, 11), (11, 11), (22, 10)]], axis=-1)


def grade(values, table):
    log = np.log10(np.maximum(values * 5.555555820465088 + .04799599945545, 1.e-30))
    coord = np.clip(log * .244160994887352 + .3860360085964203, 0, 1) * 31
    index = coord.astype(int)
    frac = coord - index
    rgb = np.zeros_like(coord)
    for k in range(8):
        offset = np.array([k & 1, (k >> 1) & 1, (k >> 2) & 1])
        weight = np.prod(np.where(offset, frac, 1 - frac), axis=1)
        rgb += weight[:, None] * table[tuple(np.minimum(31, index + offset).T)]
    return np.where(rgb <= .0031308, rgb * 12.92, 1.055 * np.maximum(0, rgb) ** (1 / 2.4) - .055) * 255


def audit(folder, project):
    root = Path(folder)
    cb = inspect(root)
    profile = coefficients(cb)
    lut = Path(project) / "native-gi/captured-3534.azlut"
    require(digest(lut) == TABLE, "Unexpected grading table")
    data = lut.read_bytes()
    offset = 12 + struct.unpack_from("<I", data, 8)[0]
    values = np.frombuffer(data, "<f4", offset=offset).reshape(32, 32, 32, 4)
    require(np.array_equal(values, np.fromfile(root / "input-15724.bin", "<f2").reshape(values.shape)),
            "LUT texels do not match the capture")
    table = values[..., :3].transpose(2, 0, 1, 3)
    source = np.memmap(root / "input-16349.bin", "<f2", "r", shape=(1440, 2560, 4))
    display = np.memmap(root / "input-15929.bin", "u1", "r", shape=(1440, 2560, 4))
    bloom = unpack(np.fromfile(root / "input-15861.bin", "<u4").reshape(720, 1280))
    y, x = np.mgrid[5:1435:7, 4:2556:7].reshape(2, -1)
    xy = np.stack([x, y], axis=1)
    pixel = xy + .5
    radius2 = np.sum((pixel / [2560, 1440] - .5) ** 2, axis=1)
    delta = (pixel - [1280, 720]) * np.sqrt(radius2)[:, None]
    center = source[y, x, :3].astype(float)
    for channel, gain in [(1, .004), (2, .006)]:
        center[:, channel] = sample(source, xy - gain * delta)[:, channel]
    taps = np.stack([source[y + j, x + i, :3] for i, j in [(1, 0), (-1, 0), (0, 1), (0, -1)]], 1).astype(float)
    scattered = sample(bloom, pixel * .5 - .5) * cb[11, :3]

    def resolve(rgb):
        peak = rgb.max(axis=1)
        soft = np.clip(peak - cb[10, 1], 0, cb[10, 2])
        bright = np.maximum(peak - cb[10, 0], soft ** 2 * cb[10, 3])
        removed = rgb * (bright / peak.clip(.0001))[:, None] * cb[9, 2]
        return rgb + cb[9, 0] * (scattered - removed)

    factor = 1. - radius2[:, None] * profile["radialFalloff"]
    base = resolve(center)
    sharp = resolve(detail(center, taps, profile["sharpness"]))
    error = np.stack([abs(grade(rgb, table) - display[y, x, :3]).mean(axis=1)
                      for rgb in (base, base * factor, sharp * factor)])
    regions = {}
    for key, mask in [("frame", x >= 0), ("left", x < 1280), ("right", x >= 1280)]:
        mae = error[:, mask].mean(axis=1)
        require(mae[2] < .35 and mae[2] < mae[1] < mae[0], "Unexpected reconstruction error")
        regions[key] = dict(samples=int(mask.sum()), baseline=float(mae[0]), radial=float(mae[1]),
                            both=float(mae[2]), p99=float(np.percentile(error[2, mask], 99)))
    return dict(program=PROGRAM, event=11393, frame=3534, table=TABLE, constants=list(CONSTANTS),
                source={str(k): v[3] for k, v in RESOURCES.items()}, inputFilter=profile, grayLevelMAE=regions)
