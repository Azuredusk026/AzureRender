"""Rebuild scene-refraction materials from the complete local sampler chains."""
import argparse
import copy
import hashlib
import io
import json
from pathlib import Path
import struct
import uuid

import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import digest, read, require
from .atrium_refraction_energy import audit
from .atrium_refraction_probe import CONSTANTS, EVENTS, assemble, field
from .atrium_sign_probe import _json

REPLAY = "1bd81ac18328a89f314368b49f86e037be0f703badbe8bc2dfde86df0d185b61"
SLOTS = {
    4: ("12241", "BC7_SRGB", 1024, 5),
    5: ("12245", "BC5_UNORM", 1024, 6),
    6: ("12239", "BC7_UNORM", 1024, 7),
    8: ("12244", "BC7_UNORM", 2048, 8),
}
FORMAT = {"BC7_SRGB": 99, "BC5_UNORM": 83, "BC7_UNORM": 98}
NAME = "M_common_glass+1_001_02"


def check_bindings(event):
    entries = event["stages"]["PS"]["bindings"]
    view = {x["location"]["slot"]: x["descriptor"]["resource"] for x in entries["srv"]}
    filters = {x["location"]["slot"]: x["sampler"] for x in entries["sampler"]}
    for slot, (key, _, _, sampler) in SLOTS.items():
        require(view[slot] == "ResourceId::"+key, "Wrong texture binding")
        info = filters[sampler]
        require(info["mipBias"] == 0 and info["addressU"] == info["addressV"] == 0
                and info["maxAnisotropy"] == 8 and info["minLOD"] == 0 and info["maxLOD"] >= 11
                and all(info["filter"][k] == 4 for k in ("minify", "magnify", "mip")),
                "Expected wrapping anisotropic sampler")


def header(width, length, mips, fmt, packed):
    flags, caps = (0x81007, 0x1000) if packed else (0x2100F, 0x401008)
    return b"DDS "+struct.pack("<36I", 124, flags, width, width, length if packed else width*4,
                               0, mips, *([0]*11), 32, 4, 0x30315844, 0, 0, 0, 0, 0,
                               caps, 0, 0, 0, 0, fmt, 3, 0, 1, 0)


def convert(v, slot, invert=False):
    """Input RGB is encoded. Change row order, tangent sign and channel layout exactly once."""
    require(v.dtype == np.uint8 and v.ndim == 3 and v.shape[2] == 4 and slot in SLOTS,
            "Expected RGBA texels")
    out = v[::-1].copy()
    if slot == 5:
        xy = out[:, :, :2].astype(np.float32)/127.5 - 1.
        nz = np.sqrt(np.maximum(0., 1. - np.sum(xy*xy, axis=2)))
        out[:, :, 2] = np.rint(nz*127.5 + 127.5).astype(np.uint8)
        out[:, :, 3] = 255
        if invert:
            out[:, :, 1] = 255 - out[:, :, 1]
    elif slot == 6:
        out[:, :, 2] = out[:, :, 0]
        out[:, :, 0] = 255
        out[:, :, 3] = 255
    elif slot == 8:
        out[:, :, 1] = 255 - out[:, :, 1]
    return out


def chain(folder, entry, slot, invert=False):
    key, fmt, width, _ = SLOTS[slot]
    require(entry["event"] == 10635 and entry["frame"] == 3534 and entry["format"] == fmt
            and entry["size"] == [width, width] and len(entry["mips"]) == width.bit_length(),
            "Incomplete mip source")
    levels = []
    for i, row in enumerate(entry["mips"]):
        path = folder / f"{key}-{i}.dat"
        side = width >> i
        require(row["name"] == path.name and path.resolve().parent == folder.resolve()
                and row["length"] == path.stat().st_size == max(1, side//4)**2*16
                and digest(path) == row["sha256"], "Altered mip source")
        data = header(side, row["length"], 1, FORMAT[fmt], True) + path.read_bytes()
        with Image.open(io.BytesIO(data)) as tex:
            levels.append(convert(np.asarray(tex.convert("RGBA")), slot, invert).tobytes())
    return header(width, 0, len(levels), 29 if slot == 4 else 28, False) + b"".join(levels)


def bind(scene, project, bindings):
    out = copy.deepcopy(scene)
    assets = {entry["id"]: entry["asset"] for entry in out["resources"]}
    used = set()
    applied = {}
    for relative, (identifier, amount) in bindings.items():
        meta = read(project / (relative + ".azmeta"))
        asset = meta["id"]
        require(asset not in used, "Duplicate geometry")
        used.add(asset)
        found = [n for n in out["nodes"] if assets.get(n.get("resourceId")) == asset]
        require(len(found) == amount and all(not n.get("materialSlots") for n in found),
                "Unexpected material override or missing glass")
        for n in found:
            n["materialSlots"] = {"name:"+NAME: identifier}
            applied[n["id"]] = identifier
    return out, applied


def build(base, source, levels, report, scene, *, reflection_trace=None):
    proof = levels / "receipt.json"
    require(digest(proof) == REPLAY and report["mode"] == "both"
            and digest(source / "10635PS3.cb") == CONSTANTS, "Unverified glass inputs")
    textures = read(proof)["textures"]
    events = read(source / "events.json")
    for event in EVENTS:
        check_bindings(events[str(event)])
        values = np.fromfile(source / f"{event}PS1.cb", "<f4").reshape(-1, 4)
        require(values[26, 0] == -1., "Unexpected sample bias")
    aligned = assemble(base, source, report)
    energy = audit(source, reflection_trace) if reflection_trace is not None else None
    files, bindings = {}, {}

    def add(name, data, deps, settings):
        key = "assets/optical-levels/"+name
        identity = str(uuid.uuid5(uuid.NAMESPACE_URL, "azurerender/optical-levels/"+name))
        require(key not in files, "Duplicate output")
        files[key] = data
        files[key+".azmeta"] = _json(dict(schemaVersion=1, id=identity, dependencies=deps, settings=settings))
        return identity

    ids = {}
    for slot, (key, _, _, _) in SLOTS.items():
        for flip in ((False, True) if slot == 5 else (False,)):
            tex = chain(levels, textures[key], slot, flip)
            settings = dict(schemaVersion=1, colorSpace="srgb" if slot == 4 else "linear",
                            anisotropy=8, mipBias=-1, mipPolicy="generate", mipFilter="linear",
                            wrapU="repeat", wrapV="repeat")
            name = key + ("-green" if flip else "") + ".dds"
            ids[slot, flip] = add(name, tex, [], dict(texture=settings))
    for key, row in report["assets"].items():
        doc, chunks = read_glb(base / key)
        payload, = [data for kind, data in chunks if kind == 0x004E4942]
        emission, _ = field(doc, payload, 0)
        require(not emission[:, :, :3].any(), "Expected a black emissive map")
        size = struct.unpack_from("<I", aligned[key], 12)[0]
        converted = json.loads(aligned[key][20:20+size])
        material, = converted["materials"]
        require(material["name"] == NAME and material["emissiveTexture"] == {"index": 0}
                and material["normalTexture"] == {"index": 1}
                and material["pbrMetallicRoughness"]["baseColorTexture"] == {"index": 2}
                and material["pbrMetallicRoughness"]["metallicRoughnessTexture"] == {"index": 3}
                and [q["source"] for q in doc["textures"]] == list(range(5)), "Unexpected glass textures")
        material["extras"] = {"azureRenderMaterial": material["extras"]["azureRenderMaterial"]}
        # The exported emissive bitmap is black. Keep the input material unlit term at zero.
        material.pop("emissiveTexture")
        material["emissiveFactor"] = [0., 0., 0.]
        material["normalTexture"]["index"] = 0
        pbr = material["pbrMetallicRoughness"]
        pbr["baseColorTexture"]["index"] = 1
        pbr["metallicRoughnessTexture"]["index"] = 2
        glass = material["extras"]["azureRenderMaterial"]["sceneRefraction"]
        glass["texture"] = 3
        if energy:
            glass["environmentRetention"] = 1.
        surface = dict(asset={"version": "2.0"}, materials=[material], nodes=[],
                       textures=[dict(source=i) for i in range(4)])
        flip = row["normalConverted"]
        deps = [ids[5, flip], ids[4, False], ids[6, False], ids[8, False]]
        profile = dict(schemaVersion=3, typeId="azure.profile", parameters={}, surface=surface,
                       textures={str(i): dict(asset=u, usage="linear") for i, u in enumerate(deps)})
        prefix = "reflective-glass-" if energy else "glass-"
        name = prefix+("green" if flip else "original")+".azurematerial"
        identity = add(name, _json(profile), deps, {})
        bindings[key.removeprefix("project/")] = identity, 6 if flip else 2
    output, applied = bind(scene, base/"project", bindings)
    receipt = dict(replay=REPLAY, applied=applied,
                   files={k: hashlib.sha256(v).hexdigest() for k, v in files.items()})
    if energy:
        receipt["probeEnergy"] = energy
    return output, files, receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for item in ("base", "source", "levels", "report", "scene", "output"):
        parser.add_argument(item, type=Path)
    parser.add_argument("--reflection-trace", type=Path,
                        help="Require the verified fragment history before retaining environment specular")
    args = parser.parse_args()
    stage, files, receipt = build(args.base, args.source, args.levels, read(args.report), read(args.scene),
                                  reflection_trace=args.reflection_trace)
    files["neutral/playable.azurelevel"] = _json(stage)
    receipt.update(scene=digest(args.scene), report=digest(args.report),
                   level=hashlib.sha256(files["neutral/playable.azurelevel"]).hexdigest())
    args.output.mkdir(parents=True, exist_ok=False)
    for key, data in files.items():
        path = args.output/"project"/key
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as stream:
            stream.write(data)
    (args.output/"receipt.json").write_bytes(_json(receipt))
