"""Rebuild captured opaque paint layers from material inputs, without a reference image."""
import argparse
import hashlib
import io
import json
import struct
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import accessor, digest, read, require
from .atrium_sign_probe import _json

PROGRAM = "8eb54455b74d6b3dc10683e3ddd66450539ecd3c4a23485711426742f21e47b6"
FLOOR = {
    "base": "9acee6180a0c5ce7c041253dcf0a8d985da33a82cea19e22a52ddddc53560e56",
    "normal": "de176c85d750e7bb425ac83dcf7a38ddbcec1fc5fbaefb826297fa7f065b85b9",
    "orm": "36b0681ae1619388136cd9f8df423179dfa7743d7380efde581972db29d04f94",
}
SOURCES = {
    17: ("floor-fixed/floor-21.azurematerial",
         "49958ce1fd4335cfca5fc21762059544b4aa92412706cede2339b17465b980c5", 5299,
         "b2236e9eedf648b8bc85cb7c6d3a48d94abd12207d74bf9f8f3e6b5688f157e3",
         (16726, 16805, 16757),
         ("8fecf84c5fea89c66dee9a9e060dc86e7d9649c59fef4aa1df26905100cb4b9a",
          "7911a3ad89e28e4acb1c7c82322c7bf20935916bf719ada45f732f329791971f",
          "9ae90e5082538b2759e4e29e9e2a80bb176295e20deddf4bbb09910d76275bae")),
    46: ("content-upper/mesh-33333f3abf722379.glb",
         "2c990d3de1250255ed80d0bd64cc6804342f37285a793d5030be231bc4cf6c0a", 5467,
         "62937776adecf01d51fc17b58466e89ca51b2d8282bb65704c45cf6984dc5ca1",
         (16784, 16839, 12796),
         ("57fa6a87c3569d87375b754a1d4a1668f84105b11e2b6fdae7ea54599f50fea9",
          "03ac6d7b777f5aace6f9ad10340bfbec97a05306aab2a2a19a694c820b6e00de",
          "c6190079471e8631eb3f2d12a9c9579ee90b3a4a4c8c5d949d8a7ec9a9e63ae6")),
    19: ("content-central/mesh-c45a236465439794.glb",
         "77c87527023e609aebf72b705daadca219da0f2104186ce83db1f16a85bf91ef", 5321,
         "50ff3d0fd178e0aa88254b0877efa95a4a61a5f5a645a7d5f4f7b737e83f3901",
         (16799, 16822, 16757),
         ("ad7cb98fcf3464fd093256f59eb6527e0de3fb7f37acf45f86903eb3b56a705f",
          "e9ce56e467dcb9eee23dcc1a9dcbd8deab4dba0affcd5905b9b0d78589181264",
          "9ae90e5082538b2759e4e29e9e2a80bb176295e20deddf4bbb09910d76275bae"))
}


def fingerprint(value):
    return hashlib.sha256(json.dumps(value, sort_keys=True).encode()).hexdigest()


def inspect(source, owner):
    """Pin the draw, constants, bind slots and authored level hashes before decoding."""
    receipt = read(source / "receipt.json")
    _, _, event, expected, resources, hashes = SOURCES[owner]
    require(receipt["status"] == "passed" and receipt["frame"] == 3534, "Expected frame 3534")
    row = receipt["shaders"][str(owner)]
    stage = row["stages"][f"{event}-ps"]
    require(row["event"] == event and row["owner"] == owner and stage["binary"] == PROGRAM,
            "Unexpected surface program")
    constants = {}
    for key in ("0", "2"):
        name, h, size = stage["buffers"][key]
        path = source / name
        require(name == f"{event}-ps-{key}.bin" and path.resolve().parent == source.resolve()
                and size == path.stat().st_size and size % 16 == 0 and digest(path) == h,
                "Unexpected pixel constants")
        if key == "2":
            require(h == expected and size == 512, "Wrong paint parameters")
        constants[key] = np.fromfile(path, "<f4").reshape(-1, 4)
    require(constants["0"][26, 0] == -1., "Unexpected texture bias")
    for slot, (sid, expected) in enumerate(zip(resources, hashes, strict=True)):
        fmt = "BC7_SRGB" if slot == 0 else "BC7_UNORM"
        entry = receipt["textures"][str(sid)]
        require(stage["resources"][str(slot)] == [str(sid), fmt, 2048, 2048, 12, 0]
                and fingerprint(entry) == expected, "Changed texture binding or mip table")
        for m, item in enumerate(entry["mips"]):
            path = source / f"{sid}-{m}.dat"
            require(item["name"] == path.name and path.resolve().parent == source.resolve()
                    and path.stat().st_size == item["length"] == max(4, 2048 >> m) ** 2
                    and digest(path) == item["sha256"], "Corrupt texture level")
    return constants["2"], resources


def level(source, number, mip, size=2048):
    require(size in {1024, 2048} and 0 <= mip < size.bit_length(), "Unexpected BC7 dimensions")
    side = size >> mip
    data = (source / f"{number}-{mip}.dat").read_bytes()
    require(len(data) == max(4, side)**2, "Unexpected BC7 block count")
    header = struct.pack("<31I", 124, 0x81007, side, side, len(data), 0, 1, *([0]*11),
                         32, 4, 0x30315844, 0, 0, 0, 0, 0, 0x1000, 0, 0, 0, 0)
    payload = b"DDS " + header + struct.pack("<5I", 98, 3, 0, 1, 0) + data
    with Image.open(io.BytesIO(payload)) as decoded:
        return np.asarray(decoded.convert("RGBA").transpose(Image.Transpose.FLIP_TOP_BOTTOM))


def unpainted(mask, secondary, triangles, border=5):
    """Conservatively test each chart rectangle including neighbouring filter taps."""
    require(mask.dtype == np.uint8 and mask.ndim == 3 and mask.shape[2] >= 3
            and secondary.ndim == 2 and secondary.shape[1] == 2
            and triangles.ndim == 2 and triangles.shape[1] == 3
            and triangles.dtype.kind in "ui" and np.all(triangles >= 0)
            and np.all(triangles < len(secondary)) and border >= 0
            and np.all((secondary >= 0) & (secondary <= 1)), "Invalid secondary chart")
    height, width = mask.shape[:2]
    active = np.any(mask[:, :, :3], axis=2).astype(np.uint8)
    if border:
        active = cv2.dilate(np.pad(active, border, mode="wrap"),
                            np.ones((2*border+1, 2*border+1), np.uint8))[border:-border, border:-border]
    integral = cv2.integral(active)
    charts = secondary[triangles] * [width, height]
    low = np.minimum(np.floor(charts.min(1)).astype(int), [width-1, height-1])
    high = np.maximum(np.ceil(charts.max(1)).astype(int), low+1)
    x, y = low.T
    u, v = high.T
    return integral[v, u] - integral[y, u] - integral[v, x] + integral[y, x] == 0


def linear(values):
    return np.where(values <= .04045, values / 12.92, ((values+.055) / 1.055)**2.4)


def srgb(values):
    return np.where(values <= .0031308, 12.92*values, 1.055*values**(1/2.4)-.055)


def combine(base, packed, mask, cb):
    """Compose in linear light. The V-axis conversion also changes tangent handedness."""
    require(base.shape == packed.shape and base.shape[-1] == 4 and cb.shape == (32, 4)
            and np.isfinite(cb).all() and cb[3, 3] == 1 and not cb[25:27].any(),
            "Unsupported surface inputs")
    color = np.clip(base[..., :3]*cb[8, :3]*cb[4, 2], 0, 1)
    color += (cb[8, :3]-color)*cb[4, 0]
    rough = packed[..., 2]*(cb[0, 3]-cb[0, 2])+cb[0, 2]
    metal = base[..., 3].copy()
    if mask is not None:
        require(mask.shape[:-1] == base.shape[:-1] and mask.shape[-1] >= 3, "Mismatched coverage")
        targets = [cb[22, 1], cb[23, 0], cb[23, 3]]
        for channel in (2, 1, 0):
            tint = cb[28+channel]
            weight = mask[..., channel]*tint[3]
            color += (tint[:3]-color)*weight[..., None]
            rough += (targets[channel]-rough)*weight
            metal += (cb[24, channel]-metal)*weight
    xy = (2*packed[..., :2]-1)*np.array([1, -1], np.float32)
    xy[np.abs(xy) < .012] = 0
    z = np.sqrt(np.maximum(0, 1-(xy*xy).sum(-1))).clip(.000488)
    return color, np.concatenate((xy*cb[0, 0], z[..., None]), axis=-1), rough, metal


def sample_repeat(image, uv):
    size = uv.shape[:-1]
    pixels = uv.reshape(-1, 2)*image.shape[:2][::-1]-.5
    padded = np.pad(pixels, ((0, -len(pixels) % 256), (0, 0))).astype("f")
    result = cv2.remap(image, padded.reshape(-1, 256, 2), None, cv2.INTER_LINEAR,
                       borderMode=cv2.BORDER_WRAP)
    return result.reshape(-1, image.shape[-1])[:len(pixels)].reshape(*size, image.shape[-1])


def material_maps(source, ids, cb, *, tiled):
    require(np.array_equal(cb[[11, 12]], [[1, 1, 0, 0], [1, 1, 0, 0]])
            and cb[2, 3] == cb[3, 0] == cb[27, 0] == 0 and cb[22, 0] == 1,
            "Unsupported surface texture transforms")
    base, packed = [level(source, i, 0) for i in ids[:2]]
    side = len(base)
    if tiled:
        require(np.array_equal(cb[31], [6, 6, 0, 0]), "Expected a sixfold repeating paint mask")
        lod = np.log2(float(cb[31, 0]))
        first = int(lod)
        pair = [level(source, ids[2], j).astype("f")/255 for j in (first, first+1)]
    output = [np.full((side, side, 4), 255, np.uint8) for _ in range(3)]
    for y in range(0, side, 96):
        span = slice(y, min(side, y+96))
        aa = base[span].astype("f") / 255
        aa[..., :3] = linear(aa[..., :3])
        coverage = None
        if tiled:
            v, u = np.mgrid[span, :side]
            uv = (np.stack([u, v], axis=2)+.5)*cb[31, :2]/side
            a, b = [sample_repeat(layer, uv) for layer in pair]
            coverage = a+(b-a)*(lod-first)
        color, normal, rough, metal = combine(aa, packed[span].astype("f")/255, coverage, cb)
        for pixels, values in zip(output, (srgb(color), normal*.5+.5,
                                         np.stack((np.ones_like(rough), rough, metal), axis=-1)), strict=True):
            pixels[span, :, :3] = np.rint(values.clip(0, 1)*255).astype(np.uint8)
    return output


def pack(doc, binary):
    doc["buffers"] = [{"byteLength": len(binary)}]
    text = json.dumps(doc, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode()
    text += b" "*(-len(text) % 4)
    binary += b"\0"*(-len(binary) % 4)
    return (struct.pack("<4s4I", b"glTF", 2, 28+len(text)+len(binary), len(text), 0x4E4F534A) + text
            + struct.pack("<2I", len(binary), 0x004E4942) + binary)


def floor_textures(profile):
    surface = profile["surface"]
    material, = surface["materials"]
    pbr = material["pbrMetallicRoughness"]
    fields = pbr["baseColorTexture"], material["normalTexture"], pbr["metallicRoughnessTexture"]
    slots = [surface["textures"][t["index"]]["source"] for t in fields]
    require(len(set(slots)) == 3 and all(i >= 0 for i in slots), "Aliased surface channels")
    return [profile["textures"][str(i)]["asset"] for i in slots]


def floor_bindings(project):
    key, expected, *_ = SOURCES[17]
    require(digest(project / key) == expected, "Unexpected floor material")
    bindings = floor_textures(read(project / key))
    for asset, (name, original) in zip(bindings, FLOOR.items(), strict=True):
        path = f"floor-fixed/floor-21-{name}.png"
        meta = read(project / (path+".azmeta"))
        require(asset == meta["id"] and digest(project / path) == original,
                "Unexpected external texture")
        yield path, original


def rebuild_floor(project, source):
    entries = list(floor_bindings(project))
    cb, ids = inspect(source, 17)
    for (path, original), pixels in zip(entries, material_maps(source, ids, cb, tiled=True), strict=True):
        stream = io.BytesIO()
        Image.fromarray(pixels).save(stream, format="PNG", compress_level=2)
        result = stream.getvalue()
        yield result, dict(path=path, owner=17, event=SOURCES[17][2], source=original,
                           textureIds=ids, output=hashlib.sha256(result).hexdigest())


def rebuild(project, source, owner):
    require(owner in (19, 46), "Expected an embedded material")
    key, expected, event, _, _, _ = SOURCES[owner]
    path = project / key
    require(digest(path) == expected, "Source asset changed")
    cb, ids = inspect(source, owner)
    doc, chunks = read_glb(path)
    binary, = [data for kind, data in chunks if kind == 0x004E4942]
    binary = bytearray(binary)
    primitive, = doc["meshes"][0]["primitives"]
    material, = doc["materials"]
    triangles = accessor(doc, binary, primitive["indices"]).reshape(-1, 3).copy()
    count = len(triangles)

    def append(data, **extra):
        binary.extend(b"\0"*(-len(binary) % 4))
        doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(data), **extra))
        binary.extend(data)
        return len(doc["bufferViews"])-1

    def draw(values, index):
        view = append(values.astype("<u2").tobytes(), target=34963)
        doc["accessors"].append(dict(bufferView=view, count=int(values.size), componentType=5123, type="SCALAR"))
        return dict(primitive, indices=len(doc["accessors"])-1, material=index)

    if owner == 46:
        uv = accessor(doc, binary, primitive["attributes"]["TEXCOORD_1"]).copy()
        blank = unpainted(level(source, ids[2], 0), uv, triangles)
        require(0 < blank.sum() < count, "Expected both painted and unpainted triangles")
        # A distinct material keeps primary UV derivatives for collapsed secondary islands.
        rebuilt = dict(name=material["name"]+"-primary", doubleSided=material["doubleSided"])
        doc["materials"].append(rebuilt)
        doc["meshes"][0]["primitives"] = [draw(triangles[~blank], 0), draw(triangles[blank], 1)]
        changed = int(blank.sum())
    else:
        rebuilt = material
        changed = count

    slots = []
    for name, rgba in zip(("base", "normal", "orm"), material_maps(source, ids, cb, tiled=owner == 19),
                          strict=True):
        stream = io.BytesIO()
        Image.fromarray(rgba).save(stream, format="PNG", compress_level=2)
        doc["images"].append(dict(name=rebuilt["name"]+"-"+name, mimeType="image/png",
                                  bufferView=append(stream.getvalue())))
        slots.append(dict(index=len(doc["textures"])))
        doc["textures"].append(dict(source=len(doc["images"])-1, sampler=0))
    rebuilt["pbrMetallicRoughness"] = dict(baseColorTexture=slots[0], metallicRoughnessTexture=slots[2])
    rebuilt["normalTexture"] = slots[1]
    result = pack(doc, binary)
    return result, dict(path=key, owner=owner, event=event, source=expected, textureIds=ids,
                        triangles=count, primary=changed, secondary=count-changed,
                        output=hashlib.sha256(result).hexdigest())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--surface", choices=tuple(SOURCES), type=int, nargs="+", required=True)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    require(len(args.surface) == len(set(args.surface)), "Duplicate surface")
    args.output.mkdir(parents=True, exist_ok=False)
    receipt = dict(schemaVersion=1, input=digest(args.source / "receipt.json"), assets=[])
    for i in args.surface:
        entries = rebuild_floor(args.project, args.source) if i == 17 else [rebuild(args.project, args.source, i)]
        for payload, entry in entries:
            target = args.output / entry["path"]
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open("xb") as stream:
                stream.write(payload)
            receipt["assets"].append(entry)
    (args.output / "receipt.json").write_bytes(_json(receipt))


if __name__ == "__main__":
    main()
