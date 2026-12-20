"""Validate the shared cargo normal map at the ten recorded animation phases."""

import argparse
import copy
import hashlib
import io
import json
import struct
from pathlib import Path

import cv2
import numpy as np
from PIL import Image

from ..retarget_animation import read_glb
from .atrium_lighting_profile import SOURCE, accessor, digest, require, world_transform
from .atrium_normal_probe import convert, frame, visible_samples
from .atrium_surface_audit import (bilinear, capture_inputs, checked_path, orientation,
                                   tangent_samples, unit)


def phase_sample(times, values, phase, interpolation):
    times, values = np.asarray(times, float), np.asarray(values, float)
    require(times.ndim == 1 and len(times) >= 2 and values.ndim == 2 and values.shape[0] == len(times)
            and values.shape[1] in (1, 3) and np.isfinite(times).all() and np.isfinite(values).all()
            and np.all(np.diff(times) > 0) and times[0] <= phase <= times[-1], "Invalid phase or curve")
    if interpolation == "STEP":
        return values[np.searchsorted(times, phase, side="right") - 1]
    require(interpolation == "LINEAR", "Unverified interpolation")
    return np.array([np.interp(phase, times, row) for row in values.T])


def visible_nodes(doc, binary, phase):
    animation, = doc["animations"]
    nodes = doc["nodes"]
    require(sorted(doc["scenes"][doc.get("scene", 0)]["nodes"]) == list(range(len(nodes))),
            "Expected flat box instances")
    tracks = {}

    def bind(index, path, key):
        require(0 <= index < len(nodes) and path in ("translation", "scale", "opacity")
                and (index, path) not in tracks, "Ambiguous or unexpected track")
        sampler = animation["samplers"][key]
        times = accessor(doc, binary, sampler["input"])
        values = accessor(doc, binary, sampler["output"])
        require(times.shape[1] == 1 and values.shape[1] == (1 if path == "opacity" else 3),
                "Invalid track dimensions")
        tracks[index, path] = phase_sample(times[:, 0], values, phase, sampler.get("interpolation", "LINEAR"))

    for item in animation["channels"]:
        bind(item["target"]["node"], item["target"]["path"], item["sampler"])
    for item in animation["extensions"]["AZURE_node_opacity"]["channels"]:
        bind(item["node"], "opacity", item["sampler"])
    for index, entry in enumerate(nodes):
        require(set(entry) <= {"mesh", "name", "translation", "scale", "extensions"}
                and (index, "opacity") in tracks and (index, "translation") in tracks, "Unexpected box layout")
        alpha = tracks[index, "opacity"][0]
        require(0 <= alpha <= 1, "Invalid opacity")
        if alpha <= .5:
            continue
        transform = np.eye(4)
        transform[:3, 3] = tracks[index, "translation"]
        transform[:3, :3] = np.diag(tracks.get((index, "scale"), entry.get("scale", [1., 1., 1.])))
        require(np.isfinite(transform).all() and np.linalg.det(transform) > 0., "Invalid instance scale")
        primitive, = doc["meshes"][entry["mesh"]]["primitives"]
        require(primitive.get("material", 0) == 0 and "TANGENT" not in primitive["attributes"],
                "Unexpected tangent source or material")
        yield index, transform, primitive


def corrected_slots(doc, binary, track):
    """Use the actual observed mesh at phase, preserving the whole path and velocity."""
    phase = track["phase"]
    visible = {i: transform for i, transform, _ in visible_nodes(doc, binary, phase)}
    result, body = copy.deepcopy(doc), bytearray(binary)
    animation, = result["animations"]
    expected = track["matches"]
    original = [doc["nodes"][item["node"]]["mesh"] for item in expected]
    target = [item["observedMesh"] for item in expected]
    require(expected and sorted(original) == sorted(target) and len(set(target)) == len(expected)
            and len({m["node"] for m in expected}) == len(expected), "Expected a slot permutation")

    def bounds(index):
        require(0 <= index < len(doc["meshes"]), "Invalid mesh index")
        primitive, = doc["meshes"][index]["primitives"]
        points = accessor(doc, binary, primitive["attributes"]["POSITION"])
        return np.array([points.min(0), points.max(0)], float)

    changes = []
    for item, before, after in zip(expected, original, target, strict=True):
        index = item["node"]
        require(index in visible and np.array_equal(visible[index][:3, :3], np.eye(3)),
                "Expected a visible full-size instance")
        old, new = bounds(before), bounds(after)
        require(np.shape(item["bounds"]) == (2, 3) and np.allclose(new, item["bounds"], rtol=0, atol=.0001),
                "Observation does not match the captured mesh")
        extent = float(np.max(np.abs(np.diff(new-old, axis=0))))
        if extent < .001:
            continue
        node = result["nodes"][index]
        channel, = [row for row in animation["channels"]
                    if row["target"] == {"node": index, "path": "translation"}]
        key = channel["sampler"]
        sampler = animation["samplers"][key]
        require(sum(row["sampler"] == key for row in animation["channels"]) == 1
                and all(row["sampler"] != key for row in animation["extensions"]["AZURE_node_opacity"]["channels"])
                and sampler.get("interpolation", "LINEAR") == "LINEAR", "Unsupported shared sampler")
        source = accessor(doc, binary, sampler["output"])
        require(source.dtype == np.dtype("<f4"), "Expected floating-point translation")
        shift = visible[index][:3, 3]
        # Mesh vertices include the captured pivot. A change of pivot must
        # not move a physical box to another slot along the curve.
        center_delta = new.mean(axis=0) - old.mean(axis=0) - shift
        size_delta = np.abs(np.diff(new-old, axis=0)[0])
        require(np.all(np.abs(center_delta) <= size_delta*.5 + .001),
                "Observed box belongs to a different trajectory")
        values = (source.astype(float) - shift).astype("<f4")
        error = float(np.max(np.abs(np.diff(values.astype(float)-source, axis=0))))
        require(error < 1.e-5, "Trajectory displacement changed")
        node["mesh"] = after
        node["translation"] = (np.asarray(node["translation"]) - shift).tolist()
        # Append a private view. Other animations and accessors keep their data.
        body.extend(b"\0" * (-len(body) % 4))
        result["bufferViews"].append(dict(buffer=0, byteLength=values.nbytes, byteOffset=len(body)))
        result["accessors"].append(dict(bufferView=len(result["bufferViews"])-1, count=len(values),
                                       componentType=5126, type="VEC3", min=values.min(0).tolist(),
                                       max=values.max(0).tolist()))
        sampler["output"] = len(result["accessors"])-1
        body.extend(values.tobytes())
        changes.append(dict(node=index, previous=before, mesh=after, event=item["event"],
                            extentError=extent, offset=(-shift).tolist(), maxStepError=error,
                            centerDelta=center_delta.tolist()))
    if changes:
        require(len(result["buffers"]) == 1, "Expected a single embedded buffer")
        result["buffers"][0]["byteLength"] = len(body)
        corrected = {i: matrix for i, matrix, _ in visible_nodes(result, body, phase)}
        for row in changes:
            require(np.max(np.abs(corrected[row["node"]] - np.eye(4))) < 1.e-5, "Anchor drift")
    return result, bytes(body), changes


def encode(doc, binary):
    text = json.dumps(doc, ensure_ascii=False, allow_nan=False, separators=(",", ":")).encode()
    text += b" " * (-len(text) % 4)
    binary += b"\0" * (-len(binary) % 4)
    return (struct.pack("<4sIII4s", b"glTF", 2, 28+len(text)+len(binary), len(text), b"JSON") + text
            + struct.pack("<I4s", len(binary), b"BIN\0") + binary)


def mip_levels(x, y, uv, shape, size):
    """Estimate the isotropic mip from two same-surface screen derivatives."""
    x, y = np.asarray(x), np.asarray(y)
    require(x.ndim == 1 and x.shape == y.shape and np.shape(uv) == (len(x), 2) and len(x)
            and np.isfinite(uv).all() and np.all((x >= 0) & (x < shape[1]) & (y >= 0) & (y < shape[0]))
            and len(np.unique(y * shape[1] + x)) == len(x), "Invalid texel correspondences")
    lookup = np.full(shape, -1, np.int32)
    lookup[y, x] = np.arange(len(x))
    right = lookup[y, np.minimum(x+1, shape[1]-1)]
    down = lookup[np.minimum(y+1, shape[0]-1), x]
    neighbors = np.stack([right, down], axis=1)
    delta = (uv[neighbors] - uv[:, None]) * size
    footprint = np.linalg.norm(delta, axis=-1).max(1)
    valid = (x+1 < shape[1]) & (y+1 < shape[0]) & (right >= 0) & (down >= 0) & (footprint <= 64.)
    require(valid.any(), "No unambiguous texel footprint")
    return np.log2(np.maximum(1., footprint[valid])), valid


def mip_sample(image, uv, mip):
    require(image.ndim == 3 and image.shape[2] == 3 and min(image.shape[:2]) >= 64
            and np.shape(mip) == (len(uv),) and np.all((mip >= 0) & (mip <= 6)), "Invalid mip interval")
    result = np.zeros((len(uv), 3))
    for level in range(7):
        weight = np.maximum(1. - np.abs(mip-level), 0.)
        keep = weight > 0
        if keep.any():
            result[keep] += bilinear(image, uv[keep]) * weight[keep, None]
        if level < 6:
            image = cv2.resize(image, None, fx=.5, fy=.5, interpolation=cv2.INTER_AREA)
    return result


def maps(doc, binary):
    material, = doc["materials"]
    require(material["alphaMode"] == "OPAQUE" and set(material["normalTexture"]) == {"index"},
            "Unexpected cargo material")
    pbr = material["pbrMetallicRoughness"]
    values, hashes = [], []
    for slot in (material["normalTexture"], pbr["baseColorTexture"], pbr["metallicRoughnessTexture"]):
        require(set(slot) == {"index"}, "Expected untransformed UV0")
        source = doc["textures"][slot["index"]]["source"]
        view = doc["bufferViews"][doc["images"][source]["bufferView"]]
        start = view.get("byteOffset", 0)
        raw = binary[start:start+view["byteLength"]]
        hashes.append(hashlib.sha256(raw).hexdigest())
        with Image.open(io.BytesIO(raw)) as image:
            require(image.format == "PNG" and image.mode in ("RGBA", "RGB"), "Expected 8-bit cargo inputs")
            values.append(np.asarray(image, dtype="f")[:, :, :3])
    require(len(set(v.shape for v in values)) == 1, "Mismatched texture dimensions")
    return material["name"], tuple(hashes), values


def collect(scene, node, doc, binary, owner, depth, packed, camera):
    base = world_transform(scene, node)
    lens = camera["cameraLens"]
    eye = np.array(camera["qaCameraPosition"])
    forward = unit(np.asarray(camera["qaCameraTarget"]) - eye)
    right = unit(np.cross(forward, camera["cameraUp"]))
    view_axes = np.stack([right, unit(np.cross(right, forward)), forward], axis=1)
    half = np.array(depth.shape[::-1]) * .5
    focal = half[1] / np.tan(.5 * lens["verticalFovRadians"])
    centre = half * (1 + np.array(lens["offsetNdc"]))
    phase = node["components"]["azure.animator"]["data"]["startTime"]
    mask = owner == 0
    hits, slots = [], []
    for index, local, primitive in visible_nodes(doc, binary, phase):
        transform = base @ local
        axes = transform[:3, :3]
        p, n, uv = [accessor(doc, binary, primitive["attributes"][name]).astype(float)
                    for name in ("POSITION", "NORMAL", "TEXCOORD_0")]
        indices = accessor(doc, binary, primitive["indices"]).reshape(-1, 3)
        tangent, sign = frame(p, n, uv, indices)
        xyz = (p @ axes.T + transform[:3, 3] - eye) @ view_axes
        attr = np.c_[unit(n @ np.linalg.inv(axes)), unit(tangent @ axes.T),
                     sign * np.sign(np.linalg.det(axes)), uv]
        rows = visible_samples(xyz, attr, indices, mask, depth, focal, centre, .1, .01)
        if rows.size:
            hits.append(rows)
            slots.append(index)
    require(hits, "Missing cargo coverage")
    rows = np.vstack(hits)
    coverage = np.zeros_like(mask)
    coverage[rows[:, 1].astype(int), rows[:, 0].astype(int)] = True
    return phase, slots, coverage, rows


def evaluate(root, attribution, source, manifest, anchors=None):
    scene, owner, _, camera, inputs, depth, packed = capture_inputs(
        root, attribution, source, manifest, slots=(2, 27, 28))
    albedo = np.fromfile(source / "native-slot-28.bin", "u1").reshape(*owner.shape, 4)[::-1, :, :3]
    resources = {r["id"]: r["asset"] for r in scene["resources"]}
    tracks, coverage, groups = [], np.zeros_like(owner, dtype=np.int16), []
    observed = {}
    if anchors is not None:
        recipe = json.loads(anchors.read_bytes())["recipe"]
        observed = {track["name"]: track for track in recipe["tracks"]}
        require(len(observed) == len(recipe["tracks"]) == 8, "Expected the eight observed animated tracks")
    shared = None
    for node in scene["nodes"]:
        uri = resources.get(node.get("resourceId", ""), "")
        if not uri.startswith("dynamics:/") or not uri.endswith(".glb"):
            continue
        require(not node.get("materialSlots") and node["components"]["azure.renderable"]["data"]["visible"],
                "Overridden or hidden boxes")
        key = "project/dynamic-logistics/" + uri.split(":/")[1]
        path = checked_path(root, key)
        doc, chunks = read_glb(path)
        binary, = [data for kind, data in chunks if kind == 0x004E4942]
        corrections = []
        if path.stem in observed:
            track = observed.pop(path.stem)
            require(track["output"] == digest(path) and abs(track["phase"] -
                    node["components"]["azure.animator"]["data"]["startTime"]) < 3.e-6,
                    "Changed track source or phase")
            doc, binary, corrections = corrected_slots(doc, binary, track)
        material, hashes, textures = maps(doc, binary)
        require(shared is None or shared == (material, hashes), "Different input binding across tracks")
        shared = material, hashes
        phase, slots, visible, hits = collect(scene, node, doc, binary, owner, depth, packed, camera)
        coverage += visible
        groups.append((visible, hits))
        raw = encode(doc, binary) if corrections else path.read_bytes()
        converted = convert(raw, material, hashes[0])
        tracks.append(dict(path=key, source=digest(path), material=material, texture=hashes[0],
                           aligned=hashlib.sha256(raw).hexdigest(), corrections=corrections,
                           output=hashlib.sha256(converted).hexdigest(),
                           slots=slots, phase=phase, owned=int(visible.sum())))
    require(not observed and len(tracks) == len({track["path"] for track in tracks}) == 10,
            "Expected ten unique cargo tracks")
    data = []
    for item, (visible, hits) in zip(tracks, groups, strict=True):
        interior = visible & (coverage == 1)
        a, uv, x, y = tangent_samples(hits, interior, packed)
        mip, keep = mip_levels(x, y, uv, owner.shape, textures[0].shape[1::-1])
        x, y, a, uv = x[keep], y[keep], a[keep], uv[keep]
        normal, color, orm = (mip_sample(img, uv, mip) for img in textures)
        b = normal / 127.5 - 1.
        proof = orientation(a, b, x, y)
        color_error = np.abs(color - albedo[y, x]).mean()
        roughness_error = np.abs(orm[:, 1] - ((packed[y, x] >> 20) & 1023) / 1023. * 255.).mean()
        item.update(samples=len(a), albedoMae=float(color_error), roughnessMae=float(roughness_error),
                    folds=proof)
        data.append(np.c_[a, b, x, y])
    rows = np.vstack(data)
    proof = orientation(rows[:, :3], rows[:, 3:6], rows[:, 6], rows[:, 7])
    return dict(event=8912, inputs=inputs, level=SOURCE, camera=digest(manifest), samples=len(rows),
                anchors=digest(anchors) if anchors is not None else None,
                owner=digest(attribution / "owner.npy"), shared=proof, tracks=tracks,
                supported=agrees(proof, tracks))


def agrees(proof, tracks):
    # The inference is made once for the shared texture. Every visible track
    # must independently improve on both sets before the binding is eligible.
    if not proof["supported"] or len(tracks) != 10:
        return False
    for item in tracks:
        if item["albedoMae"] > 8 or item["roughnessMae"] > 8:
            return False
        for split in ("discovery", "validation"):
            row = item["folds"][split]
            if (row["samples"] < 512 or row["greenCorrelation"] >= -.5
                    or row["errors"]["xY"]["mean"] >= .8 * row["errors"]["xy"]["mean"]):
                return False
    return True


def assemble(root, anchors, report, *, normals=True):
    """Rebuild the ten local overlays from verified source and anchor digests."""
    require(report["supported"] and agrees(report["shared"], report["tracks"])
            and digest(anchors) == report["anchors"], "Missing confirmed cargo evidence")
    observed = {item["name"]: item for item in json.loads(anchors.read_bytes())["recipe"]["tracks"]}
    result = {}
    for row in report["tracks"]:
        key = row["path"]
        path = checked_path(root, key)
        require(key not in result and digest(path) == row["source"], "Changed cargo binding")
        data = path.read_bytes()
        if path.stem in observed:
            track = observed.pop(path.stem)
            require(track["output"] == row["source"], "Unexpected motion input")
            doc, chunks = read_glb(path)
            binary, = [data for kind, data in chunks if kind == 0x004E4942]
            doc, binary, changes = corrected_slots(doc, binary, track)
            require(changes == row["corrections"], "Different observed slots")
            if changes:
                data = encode(doc, binary)
        require(hashlib.sha256(data).hexdigest() == row["aligned"], "Changed alignment")
        if normals:
            data = convert(data, row["material"], row["texture"])
            require(hashlib.sha256(data).hexdigest() == row["output"], "Changed conversion")
        result[key] = data
    require(not observed, "Incomplete trajectory set")
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("root", "attribution", "source", "manifest", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--anchors", type=Path)
    parser.add_argument("--overlays", type=Path, help="New output directory with only verified local GLBs")
    args = parser.parse_args()
    cv2.setNumThreads(1)
    result = evaluate(args.root, args.attribution, args.source, args.manifest, args.anchors)
    if args.overlays is not None:
        require(args.anchors is not None, "The complete source-anchored proof is required")
        files = assemble(args.root, args.anchors, result)
        args.overlays.mkdir(parents=True, exist_ok=False)
        for key, data in files.items():
            target = args.overlays / key
            target.parent.mkdir(parents=True, exist_ok=True)
            with target.open("xb") as stream:
                stream.write(data)
    with args.output.open("x", encoding="utf-8") as stream:
        json.dump(result, stream, indent=2, ensure_ascii=False, allow_nan=False)
        stream.write("\n")
