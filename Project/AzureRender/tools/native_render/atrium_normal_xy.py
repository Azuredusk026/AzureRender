"""Recover the floor's post-filter XY normal input from captured material data."""
import argparse
import copy
import hashlib
import uuid
from pathlib import Path

import numpy as np

from .atrium_lighting_profile import digest, read, require
from .atrium_refraction_levels import header
from .atrium_sign_probe import _json
from .atrium_surface_layers import SOURCES, floor_bindings, floor_textures, inspect, level

MATERIAL = SOURCES[17][0]
TEXTURE = "assets/optical-levels/floor-xy-16805.dds"
IDENTITY = str(uuid.uuid5(uuid.NAMESPACE_URL, "azurerender/" + TEXTURE))
DEAD_ZONE = .012


def convert(data):
    """The BC7 reader has reversed V. Transfer the change of basis to Y once."""
    require(data.dtype == np.uint8 and data.ndim == 3 and data.shape[-1] == 4
            and data.shape[0] == data.shape[1] and data.shape[0] > 0, "Expected square RGBA8")
    pixels = data.copy()
    pixels[..., 1] = 255 - pixels[..., 1]
    return pixels


def decode(sample, threshold=DEAD_ZONE):
    """Reference interpretation of a filtered, *unsigned* normalized XY sample."""
    require(sample.shape[-1] == 2 and np.all((sample >= 0) & (sample <= 1))
            and 0 <= threshold < 1, "Invalid normalized sample or dead zone")
    xy = sample*2 - 1
    xy = np.where(np.abs(xy) < threshold, 0., xy)
    z = np.sqrt(np.maximum(0., 1. - (xy*xy).sum(axis=-1))).clip(1/2048.)
    return np.concatenate([xy, z[..., None]], axis=-1)


def bind(profile, metadata, *, authored):
    profile, metadata = copy.deepcopy((profile, metadata))
    original = floor_textures(profile)[1]
    deps = metadata["dependencies"]
    require(len(set(deps)) == len(deps) and set(deps) == {x["asset"] for x in profile["textures"].values()}
            and original in deps and IDENTITY not in deps, "Invalid material dependencies")
    surface = profile["surface"]
    info = surface["materials"][0]["normalTexture"]
    require(set(info) == {"index"}, "Existing normal decode settings")
    info["extras"] = dict(azureNormalXY=dict(schemaVersion=1, deadZone=DEAD_ZONE))
    if authored:
        slot = surface["textures"][info["index"]]["source"]
        binding = profile["textures"][str(slot)]
        require(binding == {"asset": original, "usage": "linear"}
                and sum(t["asset"] == original for t in profile["textures"].values()) == 1,
                "Aliased or nonlinear normal texture")
        binding["asset"] = IDENTITY
        deps[deps.index(original)] = IDENTITY
    return profile, metadata


def build(project, source, *, authored=True):
    list(floor_bindings(project))
    cb, ids = inspect(source, 17)
    require(ids[1] == 16805 and cb[0, 0] == 1 and np.array_equal(cb[3, :2], [0, 0])
            and np.array_equal(cb[12], [1, 1, 0, 0]), "Unexpected UV or normal controls")
    meta = MATERIAL + ".azmeta"
    profile, metadata = bind(read(project/MATERIAL), read(project/meta), authored=authored)
    files = {MATERIAL: _json(profile)}
    if authored:
        mips = [convert(level(source, ids[1], m)).tobytes() for m in range(12)]
        files[TEXTURE] = header(2048, 0, len(mips), 28, False) + b"".join(mips)
        settings = dict(schemaVersion=1, colorSpace="linear", mipBias=-1, mipFilter="linear",
                        mipPolicy="generate", wrapU="repeat", wrapV="repeat")
        files[TEXTURE+".azmeta"] = _json(dict(schemaVersion=1, id=IDENTITY, dependencies=[],
                                              settings=dict(texture=settings)))
        files[meta] = _json(metadata)
    receipt = dict(schemaVersion=1, source=digest(source/"receipt.json"), event=SOURCES[17][2],
                   deadZone=DEAD_ZONE, sourceTexture=ids[1], levels=12 if authored else 0,
                   inputs={k: digest(project/k) for k in (MATERIAL, meta)},
                   outputs={k: hashlib.sha256(v).hexdigest() for k, v in files.items()})
    return files, receipt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("project", "source", "output"):
        parser.add_argument(arg, type=Path)
    parser.add_argument("--threshold-only", action="store_true",
                        help="Keep the exported RGB map and test just the post-filter decode.")
    args = parser.parse_args()
    files, receipt = build(args.project, args.source, authored=not args.threshold_only)
    args.output.mkdir(parents=True, exist_ok=False)
    for name, data in files.items():
        target = args.output / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
    (args.output / "receipt.json").write_bytes(_json(receipt))


if __name__ == "__main__":
    main()
