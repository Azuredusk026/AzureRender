"""Rebuild world geometry for the three captured upper arcs from local mesh inputs."""

import argparse
import hashlib
import io
from pathlib import Path

import numpy as np
from PIL import Image

from .atrium_lighting_profile import read, require
from .atrium_normal_probe import frame
from .atrium_sign_probe import _json
from .atrium_surface_layers import combine, fingerprint, level, linear, pack, sample_repeat, srgb
from .indirect_light_fixture import node

DRAW = "e1babfb93b5dd535c25ed9be105655632d8b74d027ad0ca528bee162c563e905"
LABEL = "upper-arc-5348"
ASSET = "30d491bb-1df4-509f-b339-e3a78a5c913d"


def data(folder, record, expected):
    name, size, digest = record
    path = folder / name
    require(name == expected and path.resolve().parent == folder.resolve()
            and 0 < size <= 4_194_304 and path.stat().st_size == size, "Unexpected buffer")
    raw = path.read_bytes()
    require(hashlib.sha256(raw).hexdigest() == digest, "Buffer digest mismatch")
    return raw


def verify_projection(points, post, camera, jitter):
    """Check the original VS relative projection before changing coordinate handedness."""
    clip = np.c_[points - camera[44, :3], np.ones(len(points))] @ camera[32:36]
    clip[:, :2] += clip[:, 3:] * jitter[19, 2:] * [-2, 2]
    require(np.all(clip[:, 3] > 0) and np.allclose(clip[:, 2:], post[:, 2:4], atol=.00002, rtol=0),
            "Unexpected clip depth")
    error = np.abs(clip[:, :2]/clip[:, 3:] - post[:, :2]/post[:, 3:4]) * [1280, 720]
    require(error.max() < .001, "Instance projection mismatch")
    return float(error.max())


def convert(points, post, uv, faces, min_cosine=.9998):
    """Mirror X, reverse winding and reverse V. Two basis reflections preserve tangent W."""
    axes = [-1, 1, 1]
    world = points * axes
    normal = post[:, 8:11] * axes
    tangent = post[:, 11:15] * [-1, 1, 1, 1]
    texcoord = uv[:, :2] * [1, -1]
    triangles = faces[:, [0, 2, 1]]
    a, b, c = world[triangles].transpose(1, 0, 2)
    require(np.all(np.sum(np.cross(b-a, c-a)*normal[triangles[:, 0]], axis=1) > 0),
            "Incorrect triangle orientation")
    generated, signs = frame(world, normal, texcoord, triangles)
    cosine = np.sum(generated * tangent[:, :3], axis=1)
    require(.98 <= min_cosine <= 1 and cosine.min() > min_cosine
            and np.array_equal(signs, tangent[:, 3]), "Unverified tangent basis")
    return (world, normal, tangent, texcoord, triangles), float(cosine.min())


def inputs(folder):
    info = read(folder / "receipt.json")
    row = info["events"]["5348"]
    require(info["frame"] == 3534 and info["status"] == "passed"
            and fingerprint({k: v for k, v in row.items() if k != "post"}) == DRAW
            and len(row["post"]) == 3, "Unexpected source draw")
    ps = row["stages"]["5348-ps"]
    vs = row["stages"]["5348-vs"]

    def constants(stage, name, slot):
        raw = data(folder, stage["buffers"][str(slot)], f"5348-{name}{slot}.cb")
        return np.frombuffer(raw, "<f4").reshape(-1, 4)

    camera, jitter, model = [constants(vs, "vs", k) for k in range(3)]
    cb = constants(ps, "ps", 2)
    for slot, sid in enumerate((19428, 19633, 12259)):
        for m, record in enumerate(ps["resources"][str(slot)][5]):
            data(folder, record, f"{sid}-{m}.dat")
    positions, uv = [np.frombuffer(data(folder, row["vertex"][str(i)][4], f"5348-draw.{i}.vb"),
                                   "<f4").reshape(180, 4) for i in range(2)]
    indices = data(folder, row["indices"], "5348-draw.ib")
    faces = np.frombuffer(indices, "<u2").reshape(116, 3)
    values, checks = [], []
    for j, item in enumerate(row["post"]):
        require(item["stride"] == 104 and item["count"] == 348
                and data(folder, item["indices"], f"5348-post{j}.ib") == indices, "Post index mismatch")
        raw = data(folder, item["positions"], f"5348-post{j}.bin")
        post = np.frombuffer(raw, "<f4", 180*26).reshape(180, 26)
        require(np.array_equal(uv, post[:, 4:8]), "Instance UV mismatch")
        points = np.c_[positions[:, :3], np.ones(180)] @ model[16*j:16*j+4, :3]
        error = verify_projection(points, post, camera, jitter)
        streams, cosine = convert(points, post, uv, faces)
        values.append((*streams[:4], streams[4]+180*j))
        checks.append(dict(instance=j, vertices=len(points), projectionPixels=error, tangentMin=cosine))
    return [np.concatenate(stream) for stream in zip(*values, strict=True)], cb, checks


def atlas(folder, uv, cb):
    """Keep T0's native texel grid. Sample T1 and T2 at their own repeat periods."""
    require(np.array_equal(cb[[11, 12, 31]], [[3, 3, 0, 0], [1, 1, 0, 0], [1, 1, 0, 0]])
            and cb[2, 3] == cb[3, 0] == cb[22, 0] == 0, "Unexpected UV transform")
    start = (np.floor(uv.min(0)*3072/32).astype(int)-1)*32
    width, height = (np.ceil(uv.max(0)*3072/32).astype(int)+1)*32-start
    require(0 < width <= 576 and 0 < height <= 2400, "Oversized chart")
    images = [level(folder, i, 0, size=1024).astype("f")/255 for i in (19428, 19633, 12259)]
    images[0][..., :3] = linear(images[0][..., :3])
    maps = [np.full((height, width, 4), 255, np.uint8) for _ in range(3)]
    for top in range(0, height, 64):
        region = slice(top, min(top+64, height))
        v, u = np.mgrid[region, :width]
        x, y = u + start[0], v + start[1]
        texcoord = (np.stack((x, y), axis=-1)+.5)/3072
        color, n, rough, metal = combine(images[0][y % 1024, x % 1024],
                                         sample_repeat(images[1], texcoord),
                                         sample_repeat(images[2], texcoord), cb)
        fields = (srgb(color), .5*n+.5, np.stack((np.ones_like(rough), rough, metal), axis=-1))
        for image, value in zip(maps, fields, strict=True):
            image[region, :, :3] = np.rint(value.clip(0, 1)*255).astype(np.uint8)
    return (uv*3072-start)/[width, height], maps

def encode(streams, maps, name, *, emission_strength=None):
    body, views, accessors, attrs, textures, images = bytearray(), [], [], {}, [], []

    def buffer(blob):
        body.extend(b"\0"*(-len(body) % 4))
        views.append(dict(buffer=0, byteOffset=len(body), byteLength=len(blob)))
        body.extend(blob)
        return len(views)-1

    fields = ("POSITION", "NORMAL", "TANGENT", "TEXCOORD_0")
    for key, value in zip(fields, streams[:4], strict=True):
        value = value.astype("<f4")
        require(np.isfinite(value).all() and len(value) == len(streams[0]), "Invalid vertex stream")
        attrs[key] = len(accessors)
        item = dict(bufferView=buffer(value.tobytes()), componentType=5126, count=len(value),
                    type=f"VEC{value.shape[1]}")
        if key == "POSITION":
            item.update(min=value.min(0).tolist(), max=value.max(0).tolist())
        accessors.append(item)
    faces = streams[4]
    require(faces.ndim == 2 and faces.shape[1] == 3 and faces.dtype.kind in "ui"
            and 0 <= faces.min() <= faces.max() < len(streams[0]) <= 65536, "Invalid triangle indices")
    primitive = dict(attributes=attrs, indices=len(accessors), material=0)
    accessors.append(dict(bufferView=buffer(faces.astype("<u2").tobytes()), componentType=5123,
                          count=int(faces.size), type="SCALAR"))
    labels = ("base", "normal", "orm")
    if emission_strength is not None:
        require(np.isfinite(emission_strength) and 0 < emission_strength <= 65504,
                "Invalid emission strength")
        labels += ("emission",)
    for label, pixels in zip(labels, maps, strict=True):
        png = io.BytesIO()
        Image.fromarray(pixels).save(png, format="PNG", compress_level=2)
        textures.append(dict(source=len(images), sampler=0))
        images.append(dict(name=name+"-"+label, mimeType="image/png", bufferView=buffer(png.getvalue())))
    pbr = dict(baseColorTexture=dict(index=0), metallicRoughnessTexture=dict(index=2))
    material = dict(name=name, pbrMetallicRoughness=pbr, normalTexture=dict(index=1))
    doc = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
               meshes=[dict(name=name, primitives=[primitive])], materials=[material],
               accessors=accessors, bufferViews=views, textures=textures, images=images,
               samplers=[dict(magFilter=9729, minFilter=9987, wrapS=33071, wrapT=33071)])
    if emission_strength is not None:
        extension = "KHR_materials_emissive_strength"
        material.update(emissiveTexture=dict(index=3), emissiveFactor=[1., 1., 1.],
                        extensions={extension: dict(emissiveStrength=float(emission_strength))})
        doc["extensionsUsed"] = [extension]
    return pack(doc, body)


def attach(scene, label=LABEL, asset=ASSET):
    require(all(n["id"] != label for n in scene["nodes"])
            and all(r["id"] != label and r["asset"] != asset for r in scene["resources"]),
            "Duplicate arc binding")
    entry = node(label, [0, 0, 0], rotation=[0, 0, 0], scale=[1, 1, 1], resource=label)
    return dict(scene, nodes=scene["nodes"]+[entry],
                resources=scene["resources"]+[dict(id=label, asset=asset)])


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("capture", type=Path)
    p.add_argument("scene", type=Path)
    p.add_argument("output", type=Path)
    args = p.parse_args()
    scene = attach(read(args.scene))
    streams, cb, checks = inputs(args.capture)
    streams[3], maps = atlas(args.capture, streams[3], cb)
    binary = encode(streams, maps, LABEL)
    args.output.mkdir(exist_ok=False)
    asset = args.output / "project/assets/structure" / (LABEL+".glb")
    asset.parent.mkdir(parents=True)
    asset.write_bytes(binary)
    meta = dict(schemaVersion=1, id=ASSET, settings={}, dependencies=[])
    asset.with_suffix(".glb.azmeta").write_bytes(_json(meta))
    (args.output / "scene.json").write_bytes(_json(scene))
    report = dict(draw=DRAW, instances=checks, triangles=len(streams[4]), atlas=maps[0].shape[:2],
                  output=hashlib.sha256(binary).hexdigest())
    (args.output / "receipt.json").write_bytes(_json(report))


if __name__ == "__main__":
    main()
