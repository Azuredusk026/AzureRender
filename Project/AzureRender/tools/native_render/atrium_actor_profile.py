"""Reconstruct locally verified face, skin and projected hair material inputs."""

import argparse
import copy
import hashlib
import io
import json
from pathlib import Path
import struct
import uuid

from PIL import Image

from .atrium_lighting_profile import digest, read, require
from .atrium_sign_probe import _json


DIRECTORY = "assets/linear-display-materials"
MATERIALS = {
    "face": ("material-8", "eda060bb74915b70beeeb8a29e70b956633ad72612d1d8229377a8730f9db195"),
    "body": ("material-0", "14d304b0f39380a4189ed7c27bcbb118f34ae80214ca39193082fb12404bf596"),
    "hair": ("material-9", "261fe90554255d9b26f3264364d44663f2c08b1bc9e30bb2cd59bf2007f28b7b"),
    "fringe": ("8709e04a-561b-519d-adc5-dbe6fd17494a",
               "c6f6c58d084302114c0f1d6efe5ba9f88f23346e95f58bd4f256d48274493cc8"),
}
HIGHLIGHT = "face-highlight-native-t12-production"
ASSET_ID = str(uuid.uuid5(uuid.NAMESPACE_URL, "azurerender/face-highlight-804/" + HIGHLIGHT))
FIRST_LEVEL = "507e754965d23341a9be65efe738f975d0f648693b2dc3b057d6da6970ebbcfa"
HIGHLIGHT_DDS = "6e5107d37a91e25d0b47d7f3be42e6f0b1a7d70e7eda6db9c19e615d656412ed"


def highlight_texture(source):
    """Decode the captured BC7 mip chain, preserving the authored smaller levels."""
    receipt = read(source / "receipt.json")
    require(receipt.get("status") == "passed", "Missing replay receipt")
    entry = receipt["textures"]["20933"]
    require((entry["event"], entry["frame"], entry["format"], entry["size"]) ==
            (804, 10401, "BC7_UNORM", [512, 512]) and len(entry["mips"]) == 10
            and entry["mips"][0]["sha256"] == FIRST_LEVEL, "Wrong face highlight source")
    levels = []
    for level, row in enumerate(entry["mips"]):
        side = 512 >> level
        name = f"20933-{level}.dat"
        path = source / name
        require(row["name"] == name and path.resolve().parent == source.resolve()
                and path.stat().st_size == row["length"] == max(1, side//4)**2*16
                and digest(path) == row["sha256"], "Missing or modified authored level")
        header = struct.pack("<31I", 124, 0x81007, side, side, row["length"], 0, 1, *([0]*11),
                             32, 4, 0x30315844, 0, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0)
        dds = b"DDS " + header + struct.pack("<5I", 98, 3, 0, 1, 0) + path.read_bytes()
        with Image.open(io.BytesIO(dds)) as image:
            levels.append(image.convert("RGBA").transpose(Image.Transpose.FLIP_TOP_BOTTOM).tobytes())
    header = struct.pack("<31I", 124, 0x2100F, 512, 512, 2048, 0, len(levels), *([0]*11),
                         32, 4, 0x30315844, 0, 0, 0, 0, 0, 0x401008, 0, 0, 0, 0)
    data = b"DDS " + header + struct.pack("<5I", 28, 3, 0, 1, 0) + b"".join(levels)
    require(hashlib.sha256(data).hexdigest() == HIGHLIGHT_DDS, "Highlight disagrees with the fixed-pose test")
    return data


def apply_profile(document, kind, *, saturation=True, highlight=True):
    output = copy.deepcopy(document)
    require(kind in MATERIALS and output["schemaVersion"] == 3 and output["typeId"] == "azure.profile",
            "Expected a known character material profile")
    surface = output["surface"]
    material, = surface["materials"]
    profile = material["extras"]["azureRenderMaterial"]
    require(profile["schemaVersion"] == 2 and profile["displayTransform"] == "linear"
            and profile["radianceScale"] == .25, "Different display domain")
    feature = profile["features"]
    if kind in ("hair", "fringe"):
        mode = "MASK" if kind == "hair" else "BLEND"
        require(material["alphaMode"] == mode and profile["class"] == "hair"
                and {"hair-projected-ramp", "hair-anisotropy", "diffuse-ramp"} <= set(feature),
                "Expected the two projected hair lobes")
        light = profile["hair"]["projectedRamp"]["lighting"]
        require(light.get("transparentHighlights", False) == (kind == "fringe"), "Inconsistent fringe blend")
    else:
        require(material["alphaMode"] == "OPAQUE" and profile["class"] == ("face" if kind == "face" else "skin")
                and "geometry-shadow" in feature and "overlay" not in feature, "Expected opaque face or body")
        light = profile["nprDiffuse"]
        require(light["lightingInputs"] == "host-scene-radiance", "Different lighting inputs")
    require("mainBrightnessSaturation" not in light, "Duplicate light conversion")
    if saturation:
        light["mainBrightnessSaturation"] = True
    if highlight and kind == "face":
        sdf = profile["faceSdf"]
        require("highlight" not in sdf and "face-sdf-eligible" in feature and sdf["schemaVersion"] == 2
                and sdf["headNode"] == "Bip001_Head" and "emissiveTexture" not in material
                and len(surface["textures"]) == 5 and set(output["textures"]) == set("01234"),
                "Expected the dual face material with a free highlight input")
        output["textures"]["5"] = dict(asset=ASSET_ID, usage="linear")
        surface["textures"].append(dict(source=5))
        sdf["highlight"] = dict(schemaVersion=1, texture=5, viewOffset=[.03, 0])
    return output


def build(project, source=None, *, saturation=True):
    require(saturation or source is not None, "No profile inputs selected")
    files, inputs = {}, {}
    if source is not None:
        key = DIRECTORY + "/" + HIGHLIGHT + ".dds"
        settings = dict(schemaVersion=1, usage="linear", colorSpace="linear", mipPolicy="generate",
                        mipFilter="nearest", anisotropy=1, mipBias=-1, wrapU="repeat", wrapV="repeat")
        files[key] = highlight_texture(source)
        files[key+".azmeta"] = _json(dict(schemaVersion=1, id=ASSET_ID, dependencies=[],
                                         settings=dict(texture=settings)))
        inputs["sourceLevels"] = digest(source / "receipt.json")
    for kind, (name, expected) in MATERIALS.items():
        key = DIRECTORY + "/" + name + ".azurematerial"
        path = project / key
        require(digest(path) == expected, "Changed source material")
        inputs[key] = expected
        doc = read(path)
        updated = apply_profile(doc, kind, saturation=saturation, highlight=source is not None)
        if updated == doc:
            continue
        files[key] = (json.dumps(updated, ensure_ascii=False, allow_nan=False)+"\r\n").encode()
        if source is not None and kind == "face":
            meta_key = key+".azmeta"
            meta = read(project / meta_key)
            require(meta["dependencies"] == [row["asset"] for row in doc["textures"].values()]
                    and ASSET_ID not in meta["dependencies"], "Unexpected face dependencies")
            inputs[meta_key] = digest(project / meta_key)
            meta["dependencies"].append(ASSET_ID)
            files[meta_key] = _json(meta)
    return files, dict(schemaVersion=1, inputs=inputs, saturation=saturation, highlight=source is not None,
                       output={k: hashlib.sha256(v).hexdigest() for k, v in files.items()})


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--source", type=Path)
    parser.add_argument("--highlight-only", action="store_true")
    args = parser.parse_args()
    files, receipt = build(args.project, args.source, saturation=not args.highlight_only)
    args.output.mkdir(parents=True, exist_ok=False)
    for key, data in files.items():
        path = args.output / "project" / key
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as stream:
            stream.write(data)
    (args.output / "materials.json").write_bytes(_json(receipt))
