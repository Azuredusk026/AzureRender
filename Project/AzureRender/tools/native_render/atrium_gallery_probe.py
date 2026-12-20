"""Restore an opaque gallery section with two independent texture domains from local inputs."""

import argparse
import hashlib
from pathlib import Path

import cv2
import numpy as np

from .atrium_lighting_profile import read, require
from .atrium_sign_probe import _json
from .atrium_structure_probe import attach, convert, data, encode, verify_projection
from .atrium_surface_layers import combine, fingerprint, level, linear, sample_repeat, srgb

DRAW = "4e561cf8c3bbf889dc765bd346638df768743b78810e7ee47853172c9d8aa720"
MASK = "9ae90e5082538b2759e4e29e9e2a80bb176295e20deddf4bbb09910d76275bae"
LABEL = "gallery-5193"
ASSET = "156ceb25-8872-59a0-82a3-58827c6e9fab"


def inputs(folder, other):
    info, shared = [read(p/"receipt.json") for p in (folder, other)]
    require(all(i["status"] == "passed" and i["frame"] == 3534 for i in (info, shared)),
            "Expected two captures from frame 3534")
    row = info["events"]["5193"]
    require(fingerprint({k: v for k, v in row.items() if k != "post"}) == DRAW, "Changed gallery inputs")
    ps = row["stages"]["5193-ps"]
    vs = row["stages"]["5193-vs"]
    for slot, sid in enumerate((29195, 29228)):
        for j, item in enumerate(ps["resources"][str(slot)][5]):
            data(folder, item, f"{sid}-{j}.dat")
    mask = shared["textures"]["16757"]
    require(fingerprint(mask) == MASK and ps["resources"]["2"][0] == "16757", "Wrong shared mask")
    for j, item in enumerate(mask["mips"]):
        data(other, (item["name"], item["length"], item["sha256"]), f"16757-{j}.dat")

    def floats(item, name, stride=4):
        return np.frombuffer(data(folder, item, "5193-"+name), "<f4").reshape(-1, stride)

    cam, jitter, model = [floats(vs["buffers"][str(i)], f"vs{i}.cb") for i in range(3)]
    params = floats(ps["buffers"]["2"], "ps2.cb")
    require(np.array_equal(params[[11, 12, 31]], [[1, 1, 0, 0], [1, 1, 0, 0], [1.5, 1.5, 0, 0]])
            and params[22, 0] == 1 and floats(ps["buffers"]["0"], "ps0.cb")[26, 0] == -1,
            "Unknown gallery UV transform")
    pos, uv = [floats(row["vertex"][str(i)][4], f"draw.{i}.vb") for i in range(2)]
    indices = np.frombuffer(data(folder, row["indices"], "5193-draw.ib"), "<u2").reshape(-1, 3)
    faces = indices - row["limits"][0]
    instance, = row["post"]
    post = floats(instance["positions"], "post0.bin", 26)
    require(instance["stride"] == 104 and instance["count"] == indices.size
            and np.array_equal(post[:, 4:8], uv)
            and data(folder, instance["indices"], "5193-post0.ib") == faces.tobytes(),
            "Unexpected post-VS topology")
    world = np.c_[pos[:, :3], np.ones(len(pos))] @ model[:4, :3]
    error = verify_projection(world, post, cam, jitter)
    streams, cosine = convert(world, post, uv, faces, min_cosine=.98)
    return streams, uv[:, 2:]*[1.5, -1.5], params, dict(vertices=len(pos), projectionPixels=error,
                                                      tangentMin=cosine)


def charts(points, indices, density=80, margin=6, width=2048):
    """Choose the longest triangle edge as chart baseline. Preserve winding and world texel density."""
    require(indices.ndim == 2 and indices.shape[1] == 3 and indices.dtype.kind in "iu"
            and 0 < len(indices) <= 21845 and indices.min() >= 0 and indices.max() < len(points)
            and points.ndim == 2 and points.shape[1] == 3 and np.isfinite(points).all()
            and 1 <= density <= 256 and 2 <= margin <= 32 and 16 <= width <= 4096,
            "Invalid atlas geometry")
    triangles = points[indices].astype(float)
    edge = np.roll(triangles, -1, axis=1)-triangles
    longest = np.linalg.norm(edge, axis=-1).argmax(axis=1)
    order = (longest[:, None]+np.arange(3)) % 3
    faces = np.take_along_axis(indices, order, axis=1)
    p, a, b = points[faces].astype(float).transpose(1, 0, 2)
    a -= p
    b -= p
    length = np.linalg.norm(a, axis=-1)
    cross = np.linalg.norm(np.cross(a, b), axis=-1)
    require(np.all(cross > 1.e-10) and float(length.max())*density <= width-2*margin,
            "Degenerate or oversized chart")
    height = cross / length
    delta = (a*b).sum(1)/length
    size = np.ceil(np.stack((length, height), axis=-1)*density).astype(int)+2*margin
    corner = np.zeros_like(size)
    x = y = bottom = 0
    for i in np.lexsort((np.arange(len(size)), -size[:, 0], -size[:, 1])):
        if x + size[i, 0] > width:
            x, y = 0, bottom
        corner[i] = [x, y]
        x += size[i, 0]
        bottom = max(bottom, y+int(size[i, 1]))
    require(bottom <= 4096, "Gallery exceeds atlas capacity")
    coords = np.zeros((len(faces), 3, 2))
    coords[:, 1, 0] = length*density
    coords[:, 2, 0] = delta*density
    coords[:, 2, 1] = height*density
    coords += corner[:, None, :]+margin
    return faces, coords, corner, size, (width, (bottom+31)//32*32)


def resample(folder, sid, coordinates, lod):
    """Trilinear filtering in linear color, with independent gradients for each UV set."""
    result = np.zeros((len(lod), 4), np.float32)
    for j in range(12):
        weights = 1-np.abs(lod-j)
        used = weights > 0
        if not used.any():
            continue
        source = level(folder, sid, j).astype("f")/255
        if sid == 29195:
            source[..., :3] = linear(source[..., :3])
        result[used] += sample_repeat(source, coordinates[used])*weights[used, None]
    return result


def bake(streams, secondary, params, folder, other):
    points, normals, tangents, primary, indices = streams
    faces, coords, corner, size, (width, height) = charts(points, indices)
    uv = np.c_[primary, secondary][faces]
    deriv = np.linalg.solve(coords[:, 1:]-coords[:, :1], uv[:, 1:]-uv[:, :1])
    rho = np.linalg.norm(deriv.reshape(-1, 2, 2, 2), axis=3).max(1)
    levels = np.clip(np.log2(np.maximum(1, rho*2048))-1, 0, 11)
    images = [np.full((height, width, 4), 255, np.uint8) for _ in range(3)]
    for start in range(0, height, 160):
        stop = min(start+160, height)
        labels = np.full((stop-start, width), -1, int)
        for i in np.where((corner[:, 1] < stop) & ((corner[:, 1]+size[:, 1]) > start))[0]:
            x, y = corner[i]
            u, v = corner[i]+size[i]
            labels[max(0, y-start):v-start, x:u] = i
        y, x = np.where(labels >= 0)
        k = labels[y, x]
        y += start
        delta = np.c_[x, y]+.5-coords[k, 0]
        tex = uv[k, 0]+np.einsum("ij,ijk->ik", delta, deriv[k])
        base = resample(folder, 29195, tex[:, :2], levels[k, 0])
        packed = resample(folder, 29228, tex[:, :2], levels[k, 0])
        mask = resample(other, 16757, tex[:, 2:], levels[k, 1])
        rgb, normal, roughness, metal = combine(base, packed, mask, params)
        values = (srgb(rgb), normal*.5+.5, np.c_[np.ones_like(metal), roughness, metal])
        for pixels, value in zip(images, values, strict=True):
            pixels[y, x, :3] = np.rint(value.clip(0, 1)*255).astype(np.uint8)
    flat = faces.reshape(-1)
    texcoord = coords.reshape(-1, 2)/[width, height]
    streams = [points[flat], normals[flat], tangents[flat], texcoord, np.arange(len(flat)).reshape(-1, 3)]
    return encode(streams, images, LABEL), (width, height)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("capture", "materials", "scene", "output"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    scene = attach(read(args.scene), LABEL, ASSET)
    streams, layers, cb, checks = inputs(args.capture, args.materials)
    payload, extent = bake(streams, layers, cb, args.capture, args.materials)
    args.output.mkdir(exist_ok=False)
    asset = args.output / "project/assets/structure" / (LABEL+".glb")
    asset.parent.mkdir(parents=True)
    asset.write_bytes(payload)
    asset.with_suffix(".glb.azmeta").write_bytes(_json(dict(schemaVersion=1, id=ASSET, settings={}, dependencies=[])))
    (args.output / "scene.json").write_bytes(_json(scene))
    receipt = dict(draw=DRAW, shared=MASK, checks=checks, triangles=len(streams[4]), atlas=extent,
                   output=hashlib.sha256(payload).hexdigest())
    (args.output / "receipt.json").write_bytes(_json(receipt))


if __name__ == "__main__":
    main()
