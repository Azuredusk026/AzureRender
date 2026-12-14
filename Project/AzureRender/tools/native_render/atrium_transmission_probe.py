"""Separate native transmission and light coverage, and rebuild the band trial."""
import argparse
import io
import json
import struct
from pathlib import Path

import numpy as np
from PIL import Image

from .atrium_sign_probe import (
    EFFECTS, GLYPH, LEVEL, _checked, _effect, _install, _json, emit_replay, quad_streams,
)


def partition(region, glass, lights):
    """Partition a crop by observed changes at draw boundaries, including overlaps."""
    masks = [np.asarray(mask) for mask in (region, glass, lights)]
    if any(m.dtype != bool or m.shape != masks[0].shape for m in masks):
        raise ValueError("Expected three matching boolean masks")
    region, glass, lights = masks
    return dict(pane=region & glass & ~lights, highlight=region & glass & lights,
                nonGlassLight=region & ~glass & lights, nonGlassOther=region & ~glass & ~lights)


def material_samples(texture, local):
    """Measure per-channel residuals after changing the native texture's row order."""
    source = np.asarray(texture)
    target = np.asarray(local)
    if (source.shape != target.shape or source.ndim != 3 or not source.size
            or source.dtype != np.uint8 or target.dtype != np.uint8):
        raise ValueError("Expected matching nonempty byte textures")
    error = np.abs(source[::-1].astype(np.int16) - target)
    return dict(texels=source.shape[0] * source.shape[1],
                mean=error.mean(axis=(0, 1)).tolist(), peak=error.max(axis=(0, 1)).tolist(),
                different=(error != 0).sum(axis=(0, 1)).tolist())


def straight_color(local, native):
    """Require an exact truncating premultiplication before restoring source RGBA."""
    if (local.shape != native.shape or local.ndim != 3 or local.shape[2] != 4
            or local.dtype != np.uint8 or native.dtype != np.uint8):
        raise ValueError("Expected matching RGBA8 textures")
    alpha = native[:, :, 3:]
    expected = native[:, :, :3].astype(np.uint16) * alpha // 255
    if (not np.array_equal(local[:, :, 3:], alpha) or not (alpha < 255).any()
            or not np.array_equal(local[:, :, :3], expected)):
        raise ValueError("Base texture does not match premultiplied source")
    return native.copy()


def restore_glb(data, native):
    """Repack only the selected base-color image and affected buffer offsets."""
    size, json_size = struct.unpack_from("<II", data, 8)
    if size != len(data) or data[:4] != b"glTF" or data[16:20] != b"JSON":
        raise ValueError("Invalid GLB header")
    doc = json.loads(data[20:20 + json_size])
    length, kind = struct.unpack_from("<I4s", data, 20 + json_size)
    binary = data[28 + json_size:]
    if kind != b"BIN\0" or length != len(binary) or len(doc["buffers"]) != 1:
        raise ValueError("Expected one binary buffer")
    material, = doc["materials"]
    index = material["pbrMetallicRoughness"]["baseColorTexture"]["index"]
    image = doc["images"][doc["textures"][index]["source"]]
    view = doc["bufferViews"][image["bufferView"]]
    start = view.get("byteOffset", 0)
    end = start + view["byteLength"]
    if image["mimeType"] != "image/png" or end > length or start % 4:
        raise ValueError("Expected an aligned embedded PNG")
    with Image.open(io.BytesIO(binary[start:end])) as source:
        rgba = straight_color(np.asarray(source.convert("RGBA")), native)
    stream = io.BytesIO()
    Image.fromarray(rgba).save(stream, format="PNG", compress_level=6)
    encoded = stream.getvalue()
    padding = (end - start - len(encoded)) % 4
    delta = len(encoded) + padding - (end - start)
    for other in doc["bufferViews"]:
        if other is view:
            continue
        offset = other.get("byteOffset", 0)
        if offset >= end:
            other["byteOffset"] = offset + delta
        elif offset + other["byteLength"] > start:
            raise ValueError("Overlapping image buffer view")
    view["byteLength"] = len(encoded)
    doc["buffers"][0]["byteLength"] += delta
    payload = binary[:start] + encoded + bytes(padding) + binary[end:]
    body = json.dumps(doc, ensure_ascii=False, separators=(",", ":")).encode()
    body += b" " * (-len(body) % 4)
    header = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(body) + len(payload), len(body), b"JSON")
    return header + body + struct.pack("<I4s", len(payload), kind) + payload


def decode_base(header, raw):
    """Decode the top mip of the captured BC7 sRGB glass texture into glTF row order."""
    if len(raw) != 1024 * 1024:
        raise ValueError("Expected a 1024-square BC7 level")
    head = bytearray(header)
    struct.pack_into("<III", head, 12, 1024, 1024, len(raw))
    struct.pack_into("<I", head, 28, 1)
    with Image.open(io.BytesIO(head + raw)) as image:
        return np.asarray(image.convert("RGBA"))[::-1]


def _dds(header, size, data):
    width, height, mips, fmt, (length, digest) = size
    expected = sum(((max(1, width >> i) + 3) // 4) * ((max(1, height >> i) + 3) // 4) * 16
                   for i in range(mips))
    if (len(header) != 148 or header[:4] != b"DDS " or fmt != "BC7_SRGB"
            or struct.unpack_from("<I", header, 128)[0] != 99
            or mips != max(width, height).bit_length() or min(width, height) < 4
            or width % 4 or height % 4 or length != expected or len(data) != expected):
        raise ValueError("Invalid BC7 texture metadata")
    head = bytearray(header)
    struct.pack_into("<III", head, 12, height, width, width * height)
    struct.pack_into("<I", head, 28, mips)
    return bytes(head) + _checked(data, digest)


def assemble(baseline, streams, recipe):
    """Build a checked overlay for a local copy of the 6647 scene."""
    staged = json.loads(_checked((baseline / "staged.json").read_bytes(), recipe["manifest"]))

    def read(path):
        source = (baseline / path).resolve()
        if not source.is_relative_to(baseline.resolve()):
            raise ValueError("Expected a local project file")
        return _checked(source.read_bytes(), staged[path])

    level = json.loads(read(LEVEL))
    template = read(GLYPH + "event-10480.gltf")
    header = read(GLYPH + "10480-2.dds")[:148]
    vertices = _checked((streams / "10942.bin").read_bytes(), recipe["geometry"])
    textures = {11939: read(GLYPH + "10480-0.dds")[148:],
                11937: read(GLYPH + "10480-1.dds")[148:],
                10229: read(GLYPH + "10480-2.dds")[148:],
                12179: (streams / "12179.raw").read_bytes()}
    files = {}
    for row in recipe["rows"]:
        event = int(row["event"])
        name = f"captured-light-band-{event}"
        asset = f"event-{event}.gltf"
        for path in row["sharing"]["files"]:
            _checked(read(path), row["sharing"]["digest"])
        images = []
        for resource in row["textures"]:
            image = f"band-{resource}.dds"
            images.append(image)
            files[EFFECTS + image] = _dds(header, recipe["textures"][str(resource)], textures[resource])
        attributes = quad_streams(vertices, [row["transform"]])
        files[EFFECTS + asset] = _effect(template, name, images, row["binding"], attributes)
        _install(level, name, asset, row["sharing"])
    files[LEVEL] = _json(level)
    if "glass" in recipe:
        glass = recipe["glass"]
        raw = _checked((streams / "12241.raw").read_bytes(), glass["digest"])
        native = decode_base(header, raw)
        for key in glass["files"]:
            files[key] = restore_glb(read(key), native)
    if files.keys() != recipe["output"].keys():
        raise ValueError("Unexpected output file set")
    for key, data in files.items():
        _checked(data, recipe["output"][key])
    staged.update(recipe["output"])
    files["staged.json"] = _checked(_json(staged), recipe["finalManifest"])
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--emit-replay", nargs=2, type=Path, metavar=("CAPTURE", "OUTPUT"))
    for name in ("baseline", "streams", "receipt", "destination"):
        parser.add_argument(name, type=Path, nargs="?")
    args = parser.parse_args()
    if args.emit_replay:
        emit_replay(*args.emit_replay, with_glass=True)
        return
    if not all((args.baseline, args.streams, args.receipt, args.destination)):
        parser.error("Provide baseline, streams, receipt and destination")
    recipe = json.loads(args.receipt.read_bytes())["recipe"]
    files = assemble(args.baseline, args.streams, recipe)
    args.destination.mkdir()
    for key, data in files.items():
        output = args.destination / key
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open("xb") as stream:
            stream.write(data)


if __name__ == "__main__":
    main()
