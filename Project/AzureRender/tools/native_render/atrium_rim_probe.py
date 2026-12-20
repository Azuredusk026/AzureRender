"""Recover the emissive trim submesh from captured vertex, instance and texture streams."""

import hashlib

import numpy as np

from .atrium_lighting_profile import read, require
from .atrium_shell_probe import channels, strip_emission
from .atrium_structure_probe import attach, convert, data, encode, verify_projection
from .atrium_surface_layers import fingerprint, level, linear, srgb

LABEL = "upper-rim-5706"
ASSET = "6439d53a-be53-4717-ba80-ffdacdea1d7c"
DRAW = "a8e85ce99f9fb5c5ab74225a1ccdec6a77414c1dcbb94e0ba9951bbc8e9e8ce2"
TEXTURES = ("22955", "22929")
TEXTURE_DIGESTS = {
    "22955": "18c3318105b255e699307736e30bac1bf06e8213919fb8538f018dcf1d9425db",
    "22929": "ac46981baa8e90542caccbc2474d3e0758f9c9e7e043563d056e92056b2bd50f",
}


def recover(folder):
    info = read(folder / "receipt.json")
    row = info["events"]["5706"]
    require(info["frame"] == 3534 and info["status"] == "passed" and len(row["post"]) == 3
            and fingerprint({k: v for k, v in row.items() if k != "post"}) == DRAW,
            "Unexpected rim draw")

    def constants(name, slot):
        stage = row["stages"][f"5706-{name}"]
        raw = data(folder, stage["buffers"][str(slot)], f"5706-{name}{slot}.cb")
        return np.frombuffer(raw, "<f4").reshape(-1, 4)

    camera, jitter, transform = [constants("vs", i) for i in range(3)]
    lighting, instance, material = [constants("ps", i) for i in (1, 2, 3)]
    require(lighting[27, 1] == 1 and all(np.all(instance[16*j+i] == 0)
            for j in range(3) for i in (11, 13, 15)), "Unexpected per-instance emission")
    positions, uv = [np.frombuffer(data(folder, row["vertex"][str(i)][4], f"5706-draw.{i}.vb"),
                                   "<f4").reshape(38, 4) for i in (0, 1)]
    raw_indices = data(folder, row["indices"], "5706-draw.ib")
    faces = local_indices(np.frombuffer(raw_indices, "<u2"))
    values, checks = [], []
    for j, record in enumerate(row["post"]):
        require(record["stride"] == 104 and record["count"] == 84 and
                data(folder, record["indices"], f"5706-post{j}.ib") == faces.tobytes(),
                "Unexpected local indices")
        raw = data(folder, record["positions"], f"5706-post{j}.bin")
        post = np.frombuffer(raw, "<f4", 38*26).reshape(38, 26)
        require(np.array_equal(uv, post[:, 4:8]) and np.all(post[:, 25].copy().view("<u4") == j),
                "Instance or UV mismatch")
        points = np.c_[positions[:, :3], np.ones(38)] @ transform[16*j:16*j+4, :3]
        projection = verify_projection(points, post, camera, jitter)
        streams, cosine = convert(points, post, uv, faces, .9997)
        values.append((*streams[:3], streams[3]+[0, 1], streams[4]+38*j))
        checks.append(dict(instance=j, vertices=len(points), projectionPixels=projection,
                           tangentMin=cosine))
    return [np.concatenate(stream) for stream in zip(*values, strict=True)], material, checks


def local_indices(indices):
    """The original buffer also carries the preceding 180 vertices of the arc."""
    require(indices.shape == (84,) and indices.dtype == np.dtype("<u2")
            and np.array_equal(np.unique(indices), np.arange(180, 218)),
            "Unexpected rim vertex range")
    return (indices-180).reshape(-1, 3)


def textures(folder):
    tables = read(folder / "receipt.json")["textures"]
    for key, fmt in zip(TEXTURES, ("BC7_SRGB", "BC7_UNORM"), strict=True):
        slot = tables[key]
        require(slot["frame"] == 3534 and slot["format"] == fmt and slot["size"] == [1024, 1024]
                and fingerprint(slot) == TEXTURE_DIGESTS[key], "Rim texture mismatch")
        top = slot["mips"][0]
        data(folder, (top["name"], top["length"], top["sha256"]), f"{key}-0.dat")
    return [level(folder, int(k), 0, 1024) for k in TEXTURES]


def maps(albedo, packed, cb):
    require(albedo.shape == packed.shape and albedo.ndim == 3 and albedo.shape[-1] == 4
            and albedo.dtype == packed.dtype == np.uint8, "Invalid source pixels")
    require(cb.shape == (27, 4) and np.isfinite(cb).all()
            and np.array_equal(cb[11], [1, 1, 0, 0]) and np.array_equal(cb[12], cb[11])
            and cb[2, 3] == cb[3, 0] == cb[22, 3] == 0, "Unsupported trim mapping")
    strength = float(cb[24, :3].max())
    require(strength > 0 and (cb[24, :3] >= 0).all() and cb[26, 0] == 1, "Invalid light color")
    output = [np.full_like(albedo, 255) for _ in range(4)]
    for y in range(0, len(albedo), 64):
        span = slice(y, y+64)
        al = albedo[span].astype("f")/255
        al[..., :3] = linear(al[..., :3])
        nr = packed[span].astype("f")/255
        color, rough, metal, normal = channels(al, nr, cb)
        emission = strip_emission(nr, cb)
        layers = [srgb(color), .5+.5*normal, np.stack((np.ones_like(rough), rough, metal), axis=-1),
                  srgb(emission/strength)]
        for image, value in zip(output, layers, strict=True):
            image[span, :, :3] = np.rint(value.clip(0, 1)*255).astype(np.uint8)
    return output, strength


def build(source, materials, scene):
    streams, cb, checks = recover(source)
    images, strength = maps(*textures(materials), cb)
    require(np.all((streams[3] >= 0) & (streams[3] <= 1)), "Trim needs repeat sampling")
    blob = encode(streams, images, LABEL, emission_strength=strength)
    updated = attach(scene, LABEL, ASSET)
    proof = dict(event=5706, draw=DRAW, textures=TEXTURE_DIGESTS, instances=checks,
                 emission=cb[24, :3].tolist(), indices=int(streams[4].size),
                 asset=ASSET, digest=hashlib.sha256(blob).hexdigest())
    return blob, updated, proof
