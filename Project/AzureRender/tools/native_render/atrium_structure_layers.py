"""Restore measured texture and normal bindings on individual opaque meshes."""
import argparse
import hashlib
import io
from pathlib import Path

import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import digest, read, require
from .atrium_normal_xy import DEAD_ZONE, convert
from .atrium_sign_probe import _json
from .atrium_surface_layers import level, linear, material_maps, pack, srgb

PAINT = "8eb54455b74d6b3dc10683e3ddd66450539ecd3c4a23485711426742f21e47b6"
SIMPLE = "add9337d744366fa17bf097eb8756f9ee1b5a0d255129fe9c1b7ecf9b7a60f9e"
BINDINGS = {
    16: ("content-central/mesh-cbd32c5f598fee78.glb", 5288, PAINT, (16726, 16805, 16757),
        "1188cf5b19af50c4ce63084400b514be6ce6b705e67b3580f3449a34817ff211",
        "1cfdd855af39b41b4960da1c993f05030404fd0b19102afb3804d1191765a16f"),
    20: ("content-central/mesh-d6d19e15c9d403db.glb", 6396, SIMPLE, (16784, 16839),
        "b7ac1abab3e7392b804e6f693402b759c79bad449627197f8482577453576d5d",
        "c0d51580e31639096e42699897bcfa526b9ff03a9f8964b74a3fc9c66068d90f"),
    27: ("content-central/mesh-80eb748aa8e53bfe.glb", 5261, PAINT, (16726, 16805, 16757),
        "399b544b06d59b2bb0849e90b08d10030293bfd8be1ef2bfae034bfaff19e6d6",
        "1cfdd855af39b41b4960da1c993f05030404fd0b19102afb3804d1191765a16f"),
    137: ("content-back/structure/native-acc193b8d13ad487.glb", 5453, PAINT, (16868, 16805, 16757),
        "f6b3a4db3a476a5aef3cbbdf5825dce10e5f065aaeee582bacd7983a59f2783c",
        "d1ec9ca2a1fc43caa6df55fd9af3cd7230a75f7f191e719700f49c916272b7c7"),
    139: ("content-back/structure/native-56efd9de5a3dea30.glb", 6780, SIMPLE, (16726, 16805),
        "74eaa38d30b210325f11bfd8d02f87568f990d72baf2a765db7d987bb41c1c9c",
        "01058fb891b7a0cdd67a3635332aa94fe8d1712029d90c12b0241750a7ea32e7"),
}
TEXTURES = {
    "16726-0.dat": "1ec65141b12d397d784292ff3a70894bafeb1f47b4e774b1c607ebc84ee97604",
    "16757-2.dat": "203b576442cf07986d1ccb4f7de00c07a62a2ff7ba388dbd0a4fc77697e7bfb3",
    "16757-3.dat": "ba6245676549fd77b6ec9acd423f385ff0d6d410b360a098a4c69646529b6f5e",
    "16784-0.dat": "0278d10878d6658ab91abf25bb998ddeef8cabd901a6331399b3c063a1520cbd",
    "16805-0.dat": "54288f0487c132eef7d23a818991acd7b83efb236d447fac31f40d84e28cef17",
    "16839-0.dat": "1219646a87e0afc18d54115aff87e952adafed64797f0851b7f4ba152e5857ac",
}


def inspect(capture, source, owner):
    """Validate the exact draw and each level we consume, before opening the mesh."""
    _, event, program, numbers, _, controls = BINDINGS[owner]
    receipt = read(capture / "receipt.json")
    require(receipt["frame"] == 3534 and receipt["status"] == "passed", "Unexpected capture")
    stage = receipt["events"][str(event)]["stages"][f"{event}-ps"]
    slots = stage["resources"]
    require(stage["binary"] == program and len(slots) == len(numbers)
            and all(slots[str(i)][0] == str(v) for i, v in enumerate(numbers)), "Unexpected draw bindings")
    path = capture / f"{event}-ps2.cb"
    require(stage["buffers"]["2"] == [path.name, path.stat().st_size, controls]
            and digest(path) == controls, "Unexpected material parameters")
    cb = np.fromfile(path, "<f4").reshape(-1, 4)
    require(cb.shape == ((32, 4) if program == PAINT else (13, 4)) and cb[0, 0] == 1, "Invalid parameter layout")
    files = [f"{numbers[1]}-0.dat"]
    if owner != 137:
        files.append(f"{numbers[0]}-0.dat")
    if owner in (16, 27):
        files.extend(f"{numbers[2]}-{i}.dat" for i in (2, 3))
    for name in files:
        require(digest(source / name) == TEXTURES[name], "Mismatched texture level")
    return cb, numbers, files


def simple_maps(base, packed, cb, *, roughness):
    """Base RGB is in display space. Roughness is packed in B and metallic in A."""
    require(cb[3, 3] == cb[4, 2] == 1 and cb[4, 0] == 0, "Unexpected material switches")
    require(base.shape == packed.shape and base.ndim == 3 and base.shape[-1] == 4
            and base.dtype == packed.dtype == np.uint8, "Expected matching RGBA8 levels")
    color = base.copy()
    color[:, :, :3] = np.rint(srgb(linear(base[:, :, :3].astype("f")/255.)*cb[8, :3]).clip(0, 1)*255)
    color[:, :, 3] = 255
    result = {2: color}
    if roughness:
        orm = np.full_like(color, 255)
        channel = packed[:, :, 2].astype("f")*(cb[0, 3]-cb[0, 2]) + cb[0, 2]*255
        orm[:, :, 1] = np.rint(channel.clip(0, 255))
        orm[:, :, 2] = base[:, :, 3]
        result[3] = orm
    return result


def replace_images(doc, binary, images):
    """Rewrite only private embedded image views, preserving geometry and padding."""
    require(len(doc["buffers"]) == 1 and "uri" not in doc["buffers"][0], "Expected embedded binary")
    replacement = {}
    for slot, values in images.items():
        image = doc["images"][slot]
        view = image["bufferView"]
        require(image["mimeType"] == "image/png" and "uri" not in image
                and 0 <= view < len(doc["bufferViews"]), "Expected a private PNG")
        require(sum(x.get("bufferView") == view for x in doc["images"]) == 1
                and all(x.get("bufferView") != view for x in doc["accessors"]), "Shared image view")
        data = io.BytesIO()
        Image.fromarray(values).save(data, "PNG", compress_level=2)
        replacement[view] = data.getvalue()
    output = bytearray()
    for i, view in enumerate(doc["bufferViews"]):
        start = view.get("byteOffset", 0)
        end = start + view["byteLength"]
        require(view["buffer"] == 0 and 0 <= start < end <= len(binary), "Unexpected buffer range")
        chunk = replacement.get(i, binary[start:end])
        output.extend(b"\0"*(-len(output) % 4))
        view.update(byteOffset=len(output), byteLength=len(chunk))
        output.extend(chunk)
    return pack(doc, output)


def rebuild(mesh, capture, source, owner):
    name, event, program, _, original, controls = BINDINGS[owner]
    require(digest(mesh) == original, "Mismatched mesh or prior lighting stage")
    cb, numbers, files = inspect(capture, source, owner)
    doc, chunks = read_glb(mesh)
    binary, = [b for t, b in chunks if t == 0x004E4942]
    material, = doc["materials"]
    require([item["source"] for item in doc["textures"]] == list(range(4))
            and material["normalTexture"] == {"index": 1}, "Unexpected texture mapping")
    packed = level(source, numbers[1], 0)
    images = {1: convert(packed)}
    if owner in (16, 27):
        color, _, orm = material_maps(source, numbers, cb, tiled=True)
        images[2] = color
        if owner == 16:
            images[3] = orm
    elif program == SIMPLE:
        images.update(simple_maps(level(source, numbers[0], 0), packed, cb, roughness=owner == 20))
    material["normalTexture"]["extras"] = dict(azureNormalXY=dict(schemaVersion=1, deadZone=DEAD_ZONE))
    output = replace_images(doc, binary, images)
    return output, dict(surface=owner, path=name, event=event, program=program, cb=controls, active=original,
                        inputs={k: TEXTURES[k] for k in files}, slots=sorted(images),
                        digest=hashlib.sha256(output).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("project", "capture", "source", "output"):
        parser.add_argument(key, type=Path)
    parser.add_argument("surfaces", nargs="+", choices=sorted(BINDINGS), type=int)
    args = parser.parse_args()
    require(len(set(args.surfaces)) == len(args.surfaces), "Duplicate surface")
    args.output.mkdir(parents=True, exist_ok=False)
    receipt = {}
    for owner in args.surfaces:
        key = BINDINGS[owner][0]
        data, row = rebuild(args.project/key, args.capture, args.source, owner)
        target = args.output/key
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        receipt[str(owner)] = row
    (args.output/"receipt.json").write_bytes(_json(dict(schemaVersion=1, surfaces=receipt)))


if __name__ == "__main__":
    main()
