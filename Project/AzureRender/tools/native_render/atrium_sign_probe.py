"""Check captured sign visibility and reconstruct the isolated Atrium trial."""
import argparse
import base64
import hashlib
import inspect
import json
import struct
from pathlib import Path

import numpy as np

from .atrium_effect_probe import decode_streams


def depth_hits(clip, indices, depth, changed):
    """Check changed pixel centres against front-facing clip space and reversed Z.

    Coordinates match the vertically flipped capture. D3D rasterizer positions
    are rounded to 1/256 pixel. Both edges of a shared boundary are included.
    This checks compatibility with depth, not stencil or shader coverage.
    """
    vertices = np.asarray(clip, dtype=float)
    faces = np.asarray(indices)
    if (vertices.ndim != 2 or vertices.shape[1] != 4 or not np.isfinite(vertices).all()
            or (vertices[:, 3] <= 0).any() or faces.ndim != 1 or not faces.size
            or faces.size % 3 or faces.dtype.kind not in "iu" or faces.min() < 0
            or faces.max() >= len(vertices) or depth.ndim != 2 or depth.shape != changed.shape
            or changed.dtype != bool or not np.isfinite(depth[changed]).all()):
        raise ValueError("Invalid clip vertices, triangles or depth samples")
    y, x = np.nonzero(changed)
    samples = np.column_stack((x, y)) + .5
    ndc = vertices[:, :3] / vertices[:, 3:]
    xy = np.rint((1 + ndc[:, :2]) * depth.shape[::-1] * 128) / 256
    nearest = np.full(len(x), -np.inf)
    for tri in faces.reshape(-1, 3):
        points = xy[tri]
        low, high = points.min(0), points.max(0)
        sel = np.flatnonzero((x + .5 >= low[0]) & (x + .5 <= high[0])
                             & (y + .5 >= low[1]) & (y + .5 <= high[1]))
        if not len(sel):
            continue
        basis = points[1:] - points[0]
        if np.linalg.det(basis) == 0:
            continue
        weights = (samples[sel] - points[0]) @ np.linalg.inv(basis)
        weights = np.column_stack((1 - weights.sum(1), weights))
        inside = weights.min(1) >= -1e-10
        hits = sel[inside]
        nearest[hits] = np.maximum(nearest[hits], weights[inside] @ ndc[tri, 2])
    return np.isfinite(nearest), (nearest >= depth[changed]) & (nearest >= 0) & (nearest <= 1)


def quad_streams(raw, transforms):
    """Expand instanced float3 positions and float2 UVs into one world mesh."""
    matrices = np.asarray(transforms, dtype="<f4")
    if (len(raw) != 204 or matrices.ndim != 3 or matrices.shape[1:] != (4, 3)
            or not 1 <= len(matrices) <= 16384
            or not np.isfinite(matrices).all()):
        raise ValueError("Expected 4x3 matrices and four vertices per instance")
    positions = np.frombuffer(raw, "<f4", 40).reshape(4, 10)[:, :3]
    uv = np.frombuffer(raw, "<f4", 8, 160).reshape(4, 2)
    faces = np.frombuffer(raw, "<u2", 6, 192)
    if faces.max() >= 4 or not np.isfinite(positions).all() or not np.isfinite(uv).all():
        raise ValueError("Invalid sign indices or vertex data")
    world, normals = [], []
    for matrix in matrices:
        scale = np.linalg.norm(matrix[2])
        if not scale:
            raise ValueError("Degenerate normal")
        world.append(positions @ matrix[:3] + matrix[3])
        normals.append(np.tile(matrix[2] / scale, (4, 1)))
    count = len(matrices)
    indices = faces + 4 * np.arange(count, dtype="<u2")[:, None]
    return (np.vstack(world), np.vstack(normals), np.tile(uv, (count, 1)),
            indices.ravel(), np.ones((4 * count, 4)))


def sign_streams(raw, transforms):
    if len(transforms) != 2:
        raise ValueError("Expected two sign instances")
    return quad_streams(raw, transforms)


def replay(capture, destination, with_glass=False):
    """Standalone entry point for qrenderdoc --python in a managed run."""
    import os
    import traceback
    from pathlib import Path

    import renderdoc as rd

    output = Path(destination)
    controller = handle = None
    result = 1
    try:
        handle = rd.OpenCaptureFile()
        if handle.OpenFile(capture, "", None) != rd.ResultCode.Succeeded:
            raise RuntimeError("Capture open failed")
        status, controller = handle.OpenCapture(rd.ReplayOptions(), None)
        if status != rd.ResultCode.Succeeded:
            raise RuntimeError("Replay unavailable")
        buffers = {str(b.resourceId): b.resourceId for b in controller.GetBuffers()}
        textures = {str(t.resourceId): t for t in controller.GetTextures()}
        for event, resource, offset, length, images in (
                (9869, 11593, 13815744, 10800, [10229, 5802]),
                (10942, 9934, 11181072, 204, [11720])):
            controller.SetFrameEvent(event, True)
            raw = controller.GetBufferData(buffers[f"ResourceId::{resource}"], offset, length)
            (output / f"{event}.bin").write_bytes(bytes(raw))
            if event == 9869:
                mesh = controller.GetPostVSData(0, 0, rd.MeshDataStage.VSOut)
                if mesh.vertexByteStride != 120 or mesh.numIndices != 360:
                    raise ValueError("Unexpected post-VS layout")
                data = controller.GetBufferData(mesh.vertexResourceId, mesh.vertexByteOffset,
                                                mesh.numIndices * mesh.vertexByteStride)
                (output / "9869.vb").write_bytes(bytes(data))
            for texture in images:
                t = textures[f"ResourceId::{texture}"]
                data = (controller.GetTextureData(t.resourceId, rd.Subresource(i, 0, 0))
                        for i in range(t.mips))
                (output / f"{texture}.raw").write_bytes(b"".join(map(bytes, data)))
        if with_glass:
            for event, texture in ((10383, 12179), (10635, 12241)):
                controller.SetFrameEvent(event, True)
                t = textures[f"ResourceId::{texture}"]
                levels = t.mips if texture == 12179 else 1
                data = (controller.GetTextureData(t.resourceId, rd.Subresource(i, 0, 0))
                        for i in range(levels))
                (output / f"{texture}.raw").write_bytes(b"".join(map(bytes, data)))
        result = 0
    except Exception:
        (output / "replay-error.txt").write_text(traceback.format_exc(), encoding="utf8")
    finally:
        if controller:
            controller.Shutdown()
        if handle:
            handle.Shutdown()
    os._exit(result)


def emit_replay(capture, destination, with_glass=False):
    destination.mkdir()
    script = inspect.getsource(replay)
    script += f"\nreplay({str(capture.resolve())!r}, {str(destination.resolve())!r}, {with_glass!r})\n"
    (destination / "extract.py").write_text(script, encoding="utf8")


LEVEL = "project/neutral/playable.azurelevel"
WALL = "project/content-central/mesh-bb0f3d093c1fbad8.glb"
GLYPH = "project/captured-central-glyph/"
EFFECTS = "project/captured-distortion/"


def _checked(data, expected):
    if hashlib.sha256(data).hexdigest() != expected:
        raise ValueError(f"Digest mismatch, expected {expected}")
    return data


def _json(data):
    text = json.dumps(data, ensure_ascii=False, indent=2, allow_nan=False) + "\n"
    return text.replace("\n", "\r\n").encode()


def tint_glb(data, factor):
    length, json_size = struct.unpack_from("<II", data, 8)
    if data[:4] != b"glTF" or length != len(data) or data[16:20] != b"JSON":
        raise ValueError("Unexpected GLB header")
    doc = json.loads(data[20:20 + json_size])
    doc["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"] = factor
    header = json.dumps(doc, separators=(",", ":"), ensure_ascii=False, allow_nan=False).encode()
    header += b" " * (-len(header) % 4)
    tail = data[20 + json_size:]
    sizes = struct.pack("<II", 20 + len(header) + len(tail), len(header))
    return data[:8] + sizes + b"JSON" + header + tail


def _effect(template, name, images, binding, streams):
    g = json.loads(template)
    g["asset"]["generator"] = "Verified static effect streams"
    g["images"] = [dict(uri=uri) for uri in images]
    for key in ("textures", "samplers"):
        g[key] = g[key][:len(images)]
    material = g["materials"][0]
    material["name"] = name.capitalize()
    material["extras"]["azureRenderMaterial"]["surface"] = binding
    payload = bytearray()
    for i, stream in enumerate(streams):
        raw = np.asarray(stream, dtype="<u2" if i == 3 else "<f4").tobytes()
        g["bufferViews"][i].update(byteOffset=len(payload), byteLength=len(raw))
        g["accessors"][i].update(count=len(stream))
        if i == 0:
            g["accessors"][0].update(min=stream.min(0).tolist(), max=stream.max(0).tolist())
        payload.extend(raw)
    uri = "data:application/octet-stream;base64," + base64.b64encode(payload).decode()
    g["buffers"][0].update(byteLength=len(payload), uri=uri)
    return _json(g)


def _install(scene, identifier, asset, sharing):
    source = next(n for n in scene["nodes"] if n["id"] == "captured-distortion-9078")
    scene["nodes"].append(dict(source, id=identifier, name=identifier, resourceId=identifier))
    scene["resources"].append(dict(id=identifier, asset="distortion:/" + asset))
    old, new = sharing["resources"]
    users = [n for n in scene["nodes"] if n.get("resourceId") == old["id"]]
    if ([n["id"] for n in users] != sharing["nodes"] or new not in scene["resources"]
            or any(n.get("materialSlots") for n in users)):
        raise ValueError("Unexpected instance bindings")
    for node in users:
        node["resourceId"] = new["id"]
    scene["resources"].remove(old)


def assemble(baseline, streams, recipe, wall):
    """Return the seven replacement/additional files for the verified 6601 tree."""
    def source(name):
        root = baseline.resolve()
        path = (root / name).resolve()
        if not path.is_relative_to(root):
            raise ValueError("Expected a relative project path")
        return _checked(path.read_bytes(), recipe["source"][name])

    def raw(name):
        return _checked((streams / name).read_bytes(), recipe["raw"][name])

    scene = json.loads(source(LEVEL))
    template = source(GLYPH + "event-10480.gltf")
    header = bytearray(source(GLYPH + "10480-2.dds")[:148])
    output = {WALL: tint_glb(source(WALL), recipe["factor"])}
    xyz, uv, colors, faces = decode_streams(raw("9869.bin"), 360, 360)
    post = np.frombuffer(raw("9869.vb"), "<f4").reshape(360, 30)
    matrix = np.asarray(wall["transform"], dtype="<f4")
    layer = (xyz @ matrix[:3] + matrix[3], post[:, 12:15], uv, faces, colors)
    signs = sign_streams(raw("10942.bin"), recipe["transforms"])
    for event, name, images, attributes, config in (
            (9869, "captured-wall-layer-9869", [10229, 5802], layer, wall),
            (10942, "captured-paired-signs-10942", [11720], signs, recipe)):
        for path in config["sharing"]["files"]:
            _checked(source(path), config["sharing"]["digest"])
        if event == 10942:
            struct.pack_into("<III", header, 12, 128, 256, 32768)
            struct.pack_into("<I", header, 28, 9)
        files = [f"{event}-{resource}.dds" for resource in images]
        for resource, file in zip(images, files):
            output[EFFECTS + file] = header + raw(f"{resource}.raw")
        asset = f"event-{event}.gltf"
        output[EFFECTS + asset] = _effect(template, name, files, config["binding"], attributes)
        _install(scene, name, asset, config["sharing"])
        _checked(_json(scene), recipe["levels"][str(event)])
    output[LEVEL] = _json(scene)
    if output.keys() != recipe["output"].keys():
        raise ValueError("Unexpected file set")
    for path, data in output.items():
        _checked(data, recipe["output"][path])
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    actions = parser.add_subparsers(dest="action", required=True)
    extract = actions.add_parser("emit-replay")
    extract.add_argument("capture", type=Path)
    build = actions.add_parser("assemble")
    for name in ("baseline", "streams", "receipt"):
        build.add_argument(name, type=Path)
    for sub in (extract, build):
        sub.add_argument("destination", type=Path)
    args = parser.parse_args()
    if args.action == "emit-replay":
        emit_replay(args.capture, args.destination)
        return
    recipe = json.loads(args.receipt.read_bytes())["recipe"]
    previous = args.receipt.with_name("atrium-wall-effect.json").read_bytes()
    wall = json.loads(_checked(previous.replace(b"\r\n", b"\n"), recipe["wallReceiptLF"]))["inputs"]
    manifest = (args.baseline / "staged.json").read_bytes()
    staged = json.loads(_checked(manifest, recipe["manifest"]))
    files = assemble(args.baseline, args.streams, recipe, wall)
    staged.update(recipe["output"])
    files["staged.json"] = _checked(_json(staged), recipe["finalManifest"])
    args.destination.mkdir()
    for path, data in files.items():
        target = args.destination / path
        target.parent.mkdir(parents=True, exist_ok=True)
        with target.open("xb") as stream:
            stream.write(data)


if __name__ == "__main__":
    main()
