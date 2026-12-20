"""Check individual GLB normal conventions against captured geometry before rendering."""
import argparse
import hashlib
import io
import json
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import SOURCE, accessor, digest, read, require, world_transform
from .atrium_normal_probe import compare_axes, convert, decode_world, frame, visible_samples


def unit(values):
    return values / np.maximum(np.linalg.norm(values, axis=-1, keepdims=True), 1.e-10)


def bilinear(image, coordinates):
    """Sample a repeating linear normal map using texel centres."""
    uv = np.asarray(coordinates, dtype=float)
    require(uv.ndim == 2 and uv.shape[1] == 2 and image.ndim == 3 and image.shape[2] == 3
            and min(image.shape) > 0 and np.isfinite(uv).all(), "Invalid texture or UVs")
    size = np.array(image.shape[:2][::-1])
    point = (uv % 1.) * size - .5
    lo = np.floor(point).astype(int)
    dx, dy = np.split(point - lo, 2, axis=1)
    x0, y0 = (lo % size).T
    x1, y1 = ((lo + 1) % size).T
    a = image[y0, x0] * (1. - dx) + image[y0, x1] * dx
    b = image[y1, x0] * (1. - dx) + image[y1, x1] * dx
    return a * (1. - dy) + b * dy


def orientation(native, predicted, x, y, *, green_only=False):
    """Reserve disjoint spatial tiles and test the inferred sign on each half."""
    require(len(native) == len(predicted) == len(x) == len(y) and len(x) > 0, "Unaligned samples")
    held_out = ((np.asarray(x) // 32 + np.asarray(y) // 32) % 2) == 1
    output = {}
    for key, mask in (("discovery", ~held_out), ("validation", held_out)):
        a, b = native[mask], predicted[mask]
        row = {"samples": len(a), "supported": False}
        if len(a) >= 128:
            errors = compare_axes(a, b)
            before, after = [errors[item]["mean"] for item in ("xy", "xY")]
            corr = (float(np.corrcoef(a[:, 1], b[:, 1])[0, 1])
                    if min(a[:, 1].std(), b[:, 1].std()) > 1.e-6 else 0.)
            support = (corr <= -.8 and before - after >= .4 and after <= .8 * before and
                       after <= min(errors["XY"]["mean"], errors["Xy"]["mean"]) + .05)
            # For near-constant red maps, do not infer an X convention from
            # quantization noise. Y must improve both possible signs of X.
            red_sigma, green_sigma = b[:, :2].std(0)
            if green_only:
                other, both = errors["Xy"]["mean"], errors["XY"]["mean"]
                support = (len(a) >= 2048 and corr <= -.95 and red_sigma < .01 and green_sigma > .02
                           and min(before - after, other - both) >= .25
                           and after <= .8 * before and both <= .8 * other)
            row.update(greenCorrelation=corr, redStd=float(red_sigma), greenStd=float(green_sigma),
                       errors=errors, supported=bool(support))
        output[key] = row
    output["supported"] = all(item["supported"] for item in output.values())
    output["test"] = "green-only" if green_only else "joint-axes"
    return output


def tangent_samples(rows, owned, packed):
    require(owned.ndim == 2 and owned.dtype == bool and packed.shape == owned.shape
            and rows.ndim == 2 and rows.shape[1] == 11 and np.isfinite(rows).all(), "Invalid raster")
    x, y = rows[:, :2].astype(int).T
    require(np.all((x >= 0) & (x < owned.shape[1]) & (y >= 0) & (y < owned.shape[0])),
            "Out-of-bounds coverage")
    pixel = y * owned.shape[1] + x
    single = np.bincount(pixel)[pixel] == 1
    interior = cv2.erode(owned.astype(np.uint8), np.ones((5, 5), np.uint8),
                         borderType=cv2.BORDER_CONSTANT, borderValue=0)
    normal = unit(rows[:, 2:5])
    tangent = rows[:, 5:8]
    tangent = unit(tangent - normal * (tangent * normal).sum(1, keepdims=True))
    bitangent = np.cross(normal, tangent) * rows[:, 8:9]
    basis = np.stack([tangent, bitangent, normal], axis=2)
    good = single & (interior[y, x] != 0) & (np.abs(np.abs(np.linalg.det(basis)) - 1) < 1.e-4)
    require(good.any(), "No unambiguous interior samples")
    x, y = x[good], y[good]
    native = np.einsum("ni,nij->nj", decode_world(packed[y, x]), basis[good])
    return native, rows[good, 9:11], x, y


def checked_path(root, key):
    path = (root / key).resolve()
    require(path.is_relative_to((root / "project").resolve()) and path.suffix == ".glb",
            "Expected a local project GLB")
    return path


def inspect_surface(root, scene, mesh, owned, packed, depth, camera, *, green_only=False):
    path = checked_path(root, mesh["path"])
    asset_id = read(path.with_suffix(".glb.azmeta"))["id"]
    resource, = [r["id"] for r in scene["resources"] if r["asset"] == asset_id]
    nodes = {n["id"]: n for n in scene["nodes"]}
    doc, chunks = read_glb(path)
    binary, = [b for kind, b in chunks if kind == 0x004E4942]
    primitive, = doc["meshes"][0]["primitives"]
    material, = doc["materials"]
    require(primitive["material"] == 0 and material["name"] == mesh["material"] and
            len(doc["nodes"]) == 1 and set(doc["nodes"][0]) <= {"name", "mesh"} and
            "TANGENT" not in primitive["attributes"] and "normalTexture" in material,
            "Unsupported geometry or normal binding")
    texture = material["normalTexture"]
    uv_index = texture.get("texCoord", 0)
    slots = [material.get(key) for key in ("emissiveTexture", "occlusionTexture")]
    slots += [material.get("pbrMetallicRoughness", {}).get(key)
              for key in ("baseColorTexture", "metallicRoughnessTexture")]
    require(set(texture) <= {"index", "texCoord"} and uv_index == 0 and all(
        slot is None or slot.get("texCoord", 0) == uv_index for slot in slots),
        "Expected an untransformed common UV domain")
    source = doc["textures"][texture["index"]]["source"]
    view = doc["bufferViews"][doc["images"][source]["bufferView"]]
    offset = view.get("byteOffset", 0)
    raw = binary[offset:offset + view["byteLength"]]
    with Image.open(io.BytesIO(raw)) as image:
        require(image.format == "PNG" and image.mode == "RGBA", "Expected a linear RGBA PNG")
        normal = np.asarray(image, np.float32)[:, :, :3] / 127.5 - 1.
    indices = accessor(doc, binary, primitive["indices"]).reshape(-1, 3)
    p, n, uv = [accessor(doc, binary, primitive["attributes"][k]).astype(float)
                for k in ("POSITION", "NORMAL", f"TEXCOORD_{uv_index}")]
    tangent, sign = frame(p, n, uv, indices)
    lens = camera["cameraLens"]
    eye = np.asarray(camera["qaCameraPosition"])
    forward = unit(np.asarray(camera["qaCameraTarget"]) - eye)
    right = unit(np.cross(forward, camera["cameraUp"]))
    view_axes = np.stack([right, unit(np.cross(right, forward)), forward], axis=1)
    half = .5 * np.asarray(depth.shape[::-1])
    focal = half[1] / np.tan(.5 * lens["verticalFovRadians"])
    centre = half * (1 + np.asarray(lens["offsetNdc"]))
    rows = []
    for name, _ in mesh["nodes"]:
        item = nodes[name]
        require(item.get("resourceId") == resource and not item.get("materialSlots") and
                item["components"]["azure.renderable"]["data"]["visible"], "Overridden or hidden mesh")
        transform = world_transform(scene, item)
        axes = transform[:3, :3]
        xyz = (p @ axes.T + transform[:3, 3] - eye) @ view_axes
        attributes = np.c_[unit(n @ np.linalg.inv(axes)), unit(tangent @ axes.T),
                           sign * np.sign(np.linalg.det(axes)), uv]
        rows.append(visible_samples(xyz, attributes, indices, owned, depth, focal, centre, .1, .01))
    samples, coords, x, y = tangent_samples(np.vstack(rows), owned, packed)
    return dict(path=mesh["path"], source=digest(path), material=mesh["material"], texCoord=uv_index,
                texture=hashlib.sha256(raw).hexdigest(), owned=int(owned.sum()),
                **orientation(samples, bilinear(normal, coords), x, y, green_only=green_only))


def bake(root, row):
    """Generate an isolated candidate from a proven binding, without modifying the source."""
    require(row["supported"] and all(row[key]["supported"] for key in ("discovery", "validation")),
            "Missing independent axis evidence")
    path = checked_path(root, row["path"])
    require(digest(path) == row["source"], "Surface changed since the audit")
    return convert(path.read_bytes(), row["material"], row["texture"])


def capture_inputs(root, attribution, source, manifest, slots=(2, 27)):
    level = root / "project/neutral/playable.azurelevel"
    require(digest(level) == SOURCE, "Expected the verified level")
    scene = read(level)
    owner = np.load(attribution / "owner.npy", allow_pickle=False)
    index = read(attribution / "idx.json")
    camera = read(manifest)
    capture = read(source / "native-surface-inputs.json")
    require(capture["event"] == 8912 and capture["status"] == "exported"
            and camera["cameraLens"]["projection"] == "perspective"
            and owner.shape == (camera["height"], camera["width"]) == (1440, 2560), "Mismatched capture")
    inputs = {}
    for slot in slots:
        item, = [i for i in capture["inputs"] if i["slot"] == slot]
        name = "native-slot-%d.bin" % slot
        require(item["file"] == name and item["dimensions"] == [2560, 1440, 1]
                and digest(source / name) == item["sha256"], "Invalid G-buffer input")
        inputs[name] = item["sha256"]
    depth = np.fromfile(source / "native-slot-2.bin", "<f4").reshape(owner.shape)[::-1]
    packed = np.fromfile(source / "native-slot-27.bin", "<u4").reshape(owner.shape)[::-1]
    depth = 1. / (9.9999 * depth + .0001)
    return scene, owner, index, camera, inputs, depth, packed


def audit(root, attribution, source, manifest, requested=None, *, green_only=False):
    scene, owner, index, camera, inputs, depth, packed = capture_inputs(root, attribution, source, manifest)
    results, skipped = {}, {}
    for key, mesh in index.items():
        if requested is not None and int(key) not in requested:
            continue
        if not mesh.get("path") or sum(count for _, count in mesh["nodes"]) < 256:
            skipped[key] = "Insufficient visible coverage"
            continue
        try:
            results[key] = inspect_surface(root, scene, mesh, owner == int(key), packed, depth, camera,
                                           green_only=green_only)
        except ValueError as error:
            skipped[key] = str(error)
    return dict(event=8912, inputs=inputs, level=SOURCE, camera=digest(manifest),
                owner=digest(attribution / "owner.npy"), index=digest(attribution / "idx.json"),
                surfaces=results, skipped=skipped)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("root", "attribution", "source", "manifest", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--owners", type=int, nargs="+")
    parser.add_argument("--green-only", action="store_true")
    args = parser.parse_args()
    cv2.setNumThreads(1)
    results = audit(args.root, args.attribution, args.source, args.manifest, args.owners,
                    green_only=args.green_only)
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(results, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")


if __name__ == "__main__":
    main()
