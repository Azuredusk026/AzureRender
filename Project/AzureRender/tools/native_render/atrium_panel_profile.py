"""Rebind the wall panel color using the original draw's linear tint and BC7 texture."""
import hashlib
import io
from pathlib import Path

import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import digest, read, require
from .atrium_surface_layers import level, pack


KEY = "content-back/structure/native-8173256ac46878b5.glb"
MODEL = "62b19207c2ec25d03c7d8425410eb08188fe9a47bf7326f378b502fe3ab6e905"
PROGRAM = "add9337d744366fa17bf097eb8756f9ee1b5a0d255129fe9c1b7ecf9b7a60f9e"
MATERIAL = "d9fa7d729f4692b5606b0aecd2a74f332449c20235beca6d69f12625406c4521"
COLOR = "1ec65141b12d397d784292ff3a70894bafeb1f47b4e774b1c607ebc84ee97604"


def binding(cb):
    require(cb.shape == (13, 4) and np.isfinite(cb).all()
            and np.array_equal(cb[11:13], [[1, 1, 0, 0]] * 2)
            and cb[2, 3] == cb[3, 0] == cb[4, 0] == 0 and cb[3, 3] == 1
            and cb[4, 2] == cb[8, 3] == 1 and np.all((cb[8, :3] >= 0) & (cb[8, :3] <= 1)),
            "Expected the unpainted primary UV and bounded linear tint")
    return cb[8].tolist()


def inspect(field, source):
    rec = read(field / "receipt.json")
    require(rec["frame"] == 3534 and rec["status"] == "passed", "Invalid lighting trace")
    ps = rec["events"]["6274"]["stages"]["6274-ps"]
    require(ps["binary"] == PROGRAM and ps["resources"]["0"] == ["16726", "BC7_SRGB", 2048, 2048, 12]
            and ps["resources"]["1"][0] == "16805", "Unexpected wall panel draw")
    name, size, sig = ps["buffers"]["2"]
    require(name == "6274-ps2.cb" and size == 208 and digest(field / name) == sig == MATERIAL,
            "Unexpected wall panel material")
    require(digest(source / "16726-0.dat") == COLOR, "Missing original color texture")
    return binding(np.fromfile(field / name, "<f4").reshape(-1, 4))


def updated(doc, binary, rgb, factor):
    material, = doc["materials"]
    surface = material["pbrMetallicRoughness"]
    require(material["name"] == "M_mod_map01_zmdbuliding+1_002_23"
            and material.get("alphaMode", "OPAQUE") == "OPAQUE"
            and surface["baseColorTexture"] == dict(index=2) and "baseColorFactor" not in surface,
            "Unexpected wall panel slots")
    image = doc["textures"][2]["source"]
    require(sum(t["source"] == image for t in doc["textures"]) == 1
            and rgb.shape == (2048, 2048, 3) and rgb.dtype == np.uint8, "Shared or invalid image")
    # Alpha in the source BC7 is metallic. Keep the existing metallic map.
    stream = io.BytesIO()
    Image.fromarray(rgb).save(stream, format="PNG", compress_level=2)
    payload = stream.getvalue()
    binary += b"\0" * (-len(binary) % 4)
    doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(payload)))
    doc["images"][image] = dict(mimeType="image/png", bufferView=len(doc["bufferViews"]) - 1)
    surface["baseColorFactor"] = factor
    return pack(doc, binary + payload)


def derive(project, source, field):
    path = Path(project) / KEY
    require(digest(path) == MODEL, "Unexpected wall panel geometry")
    factor = inspect(field, source)
    doc, data = read_glb(path)
    pixels = level(source, 16726, 0)
    out = updated(doc, data[1][1], pixels[..., :3], factor)
    return out, dict(path=KEY, event=6274, texture=16726, source=MODEL, color=COLOR, program=PROGRAM,
                     uniform=MATERIAL, factor=factor, digest=hashlib.sha256(out).hexdigest())


def _trilinear(texture, uv, mips):
    import cv2
    from .atrium_surface_layers import sample_repeat
    require(texture.ndim == 3 and texture.shape[0] == texture.shape[1] and texture.shape[2] == 3,
            "Expected square RGB texture")
    lod = mips.clip(0, 9)
    values = np.zeros((len(uv), 3), dtype=np.float32)
    for index in range(10):
        weight = np.maximum(1 - np.abs(lod - index), 0)
        active = weight > 0
        if active.any():
            values[active] += weight[active, None] * sample_repeat(texture, uv[active])
        if index >= np.max(lod) or texture.shape[0] == 1:
            break
        texture = cv2.resize(texture, None, fx=.5, fy=.5, interpolation=cv2.INTER_AREA)
    return values


def _paired_samples(samples, owners):
    import cv2
    x, y, uv = (samples[k] for k in ("x", "y", "uv"))
    require(owners.shape == (1440, 2560) and x.ndim == 1 and x.shape == y.shape
            and uv.shape == (len(x), 2) and np.isfinite(uv).all()
            and np.all((0 <= x) & (x < 2560) & (0 <= y) & (y < 1440)), "Invalid visible coordinates")
    pixel = y * 2560 + x
    domain = cv2.erode((owners == 89).astype("u1"), np.ones((5, 5), "u1"))
    valid = (np.bincount(pixel)[pixel] == 1) & (domain[y, x] > 0)
    lookup = np.full(owners.shape, -1, dtype=np.int32)
    lookup[y[valid], x[valid]] = np.flatnonzero(valid)
    right, down = lookup[y, x ^ 1], lookup[y ^ 1, x]
    valid &= (right >= 0) & (down >= 0)
    return x, y, uv, valid, right, down


def audit(project, source, field, samples, owners, albedo):
    """Compare only visible, unambiguous fragments with both finite derivatives."""
    require(digest(samples) == "a8a716eceeee6eba2c67c17caa5cf76d43cdb66a868a159a6d962e5942e8b029"
            and digest(owners) == "2d8ed15a1c1ae8c20beabbbaadd5b880ff6f4a1f43c09d456a1b50a475c27524"
            and digest(albedo) == "da25608f6c5ccf72ec70f6db51c75e08a19b90c0452132c60fa9e6afd0f53feb",
            "Surface visibility, UVs or albedo changed")
    updated_model, proof = derive(project, source, field)
    with np.load(samples, allow_pickle=False) as data:
        x, y, uv, valid, right, down = _paired_samples(data, np.load(owners, allow_pickle=False))
    doc, chunks = read_glb(Path(project) / KEY)
    image = doc["images"][doc["textures"][2]["source"]]
    view = doc["bufferViews"][image["bufferView"]]
    offset = view.get("byteOffset", 0)
    data = chunks[1][1][offset:offset + view["byteLength"]]
    with Image.open(io.BytesIO(data)) as prior:
        old = np.asarray(prior.convert("RGB"))
    require(old.shape == (1024, 1024, 3), "Expected the original panel size")
    width = np.maximum(np.linalg.norm(uv - uv[right], axis=1), np.linalg.norm(uv - uv[down], axis=1)) * len(old)
    valid &= (width > 1.e-6) & (width < 100)
    x, y, uv, mips = x[valid], y[valid], uv[valid], np.log2(width[valid])
    require(len(x) == 159991, "Changed interior coverage")
    indices = np.arange(256, dtype=np.float64) / 255
    linear = np.where(indices > .04045, ((indices + .055) / 1.055) ** 2.4, indices / 12.92)
    native = np.memmap(albedo, "u1", "r", shape=(1440, 2560, 4))[::-1]
    truth = linear[native[y, x, :3]]
    baseline = _trilinear(linear[old], uv, mips)
    # The replacement doubles both dimensions. Use the same projected derivatives.
    corrected = _trilinear(linear[level(source, 16726, 0)[..., :3]].astype("f"), uv, mips + 1)
    corrected = corrected * proof["factor"][:3]
    results = {}
    for name, select in [("all", x >= 0), ("left", x < 2180), ("held", x >= 2180),
                         ("upper", y < 554), ("lower", y >= 554)]:
        before = np.abs(baseline[select] - truth[select])
        after = np.abs(corrected[select] - truth[select])
        require(after.mean() < before.mean(), "Panel replacement regressed")
        results[name] = dict(pixels=int(select.sum()), before=float(before.mean()), after=float(after.mean()),
                             beforeP95=float(np.percentile(before, 95)), afterP95=float(np.percentile(after, 95)),
                             wins=int((before.mean(axis=1) > after.mean(axis=1)).sum()))
    return dict(input=proof, modelBytes=len(updated_model), samples=digest(samples), owners=digest(owners),
                albedo=digest(albedo), interiors=results)
