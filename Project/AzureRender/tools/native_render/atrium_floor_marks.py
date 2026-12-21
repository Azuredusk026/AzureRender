"""Recover mask color and coverage from the matching atrium floor draw."""
from copy import deepcopy
import hashlib
import io
from pathlib import Path

import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import digest, read, require
from .atrium_surface_layers import level, pack


KEY = "content-central/mesh-194538cad0927e3e.glb"
MESH = "386fa17414df5cf5d8b239bfce6fb70d481dac16baa19f4eb9c00c0251d1f131"
PROGRAM = "22d3918eba038b6e826f69de257d9f672344310f2fe534cab2badd19ce815889"
VIEW = "fc4d4cf9b05bdf7316e3aaa95039e49772c1fd8a67b3185b755a9d99723858ad"
MATERIAL = "ea26237458b2ae6f90e0cade1b58ca3ccb02e692db85a01cda72a4ac3900dbae"
COLOR = "b33ad2f8e5e9537b35be8b0b02457283b9ccb3e42722bb0b3ab51a80bd54d98c"


def binding(view, material):
    require(view.shape == (27, 4) and material.shape == (23, 4)
            and view[26, 0] == -1 and np.array_equal(material[8], [1, 1, 1, 1])
            and np.array_equal(material[11:13], [[1, 1, 0, 0]] * 2)
            and material[22, 0] == np.float32(.731), "Unexpected mask sampling or clipping")
    return float(view[26, 0]), float(material[22, 0])


def inspect(field, source):
    record = read(field / "receipt.json")
    require(record["status"] == "passed" and record["frame"] == 3534, "Unexpected floor capture")
    ps = record["events"]["7639"]["stages"]["7639-ps"]
    require(ps["binary"] == PROGRAM and ps["resources"]["0"] == ["16716", "BC7_SRGB", 2048, 2048, 12]
            and ps["resources"]["1"] == ["336", "R8G8B8A8_UNORM", 4, 4, 1], "Unexpected floor draw")
    tables = []
    for slot, size, expected in (("0", 432, VIEW), ("2", 368, MATERIAL)):
        name = f"7639-ps{slot}.cb"
        require(ps["buffers"][slot] == [name, size, expected] and digest(field / name) == expected,
                "Unexpected floor constants")
        tables.append(np.fromfile(field / name, "<f4").reshape(-1, 4))
    require(digest(source / "16716-0.dat") == COLOR, "Unexpected mask input")
    return binding(*tables)


def updated(original, binary, rgba, cutoff):
    doc = deepcopy(original)
    material, = doc["materials"]
    require(material["name"] == "M_mdecal_com_zmdpenicon+1_001_04" and material["alphaMode"] == "MASK"
            and material["alphaCutoff"] == cutoff and material["doubleSided"]
            and material["pbrMetallicRoughness"]["baseColorTexture"] == {"index": 2}
            and doc["textures"][2] == {"sampler": 0, "source": 2}
            and doc["samplers"] == [{"magFilter": 9729, "minFilter": 9987}],
            "Unexpected mask material")
    require(rgba.dtype == np.uint8 and rgba.shape == (2048, 2048, 4), "Expected the complete RGBA mask")
    stream = io.BytesIO()
    Image.fromarray(rgba).save(stream, format="PNG", compress_level=2)
    payload = stream.getvalue()
    binary += b"\0" * (-len(binary) % 4)
    doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(payload)))
    doc["images"][2] = dict(mimeType="image/png", bufferView=len(doc["bufferViews"]) - 1)
    return pack(doc, binary + payload)


def derive(project, source, field):
    path = Path(project) / KEY
    require(digest(path) == MESH, "Unexpected floor geometry")
    bias, cutoff = inspect(field, source)
    doc, chunks = read_glb(path)
    out = updated(doc, chunks[1][1], level(source, 16716, 0), cutoff)
    return out, dict(path=KEY, event=7639, source=MESH, texture=16716, color=COLOR, program=PROGRAM,
                     material=MATERIAL, view=VIEW, nativeBias=bias, cutoff=cutoff,
                     digest=hashlib.sha256(out).hexdigest())
