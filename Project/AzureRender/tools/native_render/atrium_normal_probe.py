"""Validate tangent-space normals and convert selected embedded normal maps."""
import argparse
import hashlib
import io
import json
import struct
from pathlib import Path, PurePosixPath

import numpy as np
from PIL import Image

from .atrium_sign_probe import _checked, _json


def decode_world(packed):
    """Decode the capture's Y-up octahedral normals into engine world space."""
    values = np.asarray(packed)
    if values.dtype != np.dtype("<u4") or not values.size:
        raise ValueError("Expected packed 10-bit octahedral fields")
    x = (values & 1023) / 511.5 - 1
    z = ((values >> 10) & 1023) / 511.5 - 1
    y = 1 - (np.abs(x) + np.abs(z))
    folded = y < 0
    a = np.where(folded, np.copysign(1 - np.abs(z), x), x)
    b = np.where(folded, np.copysign(1 - np.abs(x), z), z)
    result = np.stack([-a, y, b], axis=-1)
    return result / np.linalg.norm(result, axis=-1, keepdims=True)


def frame(positions, normals, uv, indices):
    """Rebuild the loader's UV derivatives, orthogonal tangent and handedness."""
    p, n, u = [np.asarray(x, dtype=float) for x in (positions, normals, uv)]
    i = np.asarray(indices)
    if (p.ndim != 2 or p.shape[1] != 3 or n.shape != p.shape or u.shape != (len(p), 2)
            or not all(np.isfinite(a).all() for a in (p, n, u))
            or i.ndim != 2 or i.shape[1] != 3 or not i.size or i.dtype.kind not in 'iu'
            or i.min() < 0 or i.max() >= len(p)):
        raise ValueError("Expected finite indexed triangles with normals and UVs")
    dp = p[i[:, 1:]] - p[i[:, :1]]
    du = u[i[:, 1:]] - u[i[:, :1]]
    valid = np.abs(np.linalg.det(du)) >= 1.e-8
    sums = np.zeros((len(p), 2, 3))
    derivatives = np.linalg.solve(du[valid], dp[valid])
    for j in range(3):
        np.add.at(sums, i[valid, j], derivatives)
    tangent = sums[:, 0] - n * (sums[:, 0] * n).sum(1, keepdims=True)
    length = np.linalg.norm(tangent, axis=1, keepdims=True)
    # A degenerate UV chart cannot be used as evidence of normal orientation.
    tangent = np.divide(tangent, length, out=np.zeros_like(tangent), where=length >= 1.e-8)
    handedness = np.where((np.cross(n, tangent) * sums[:, 1]).sum(1) < 0, -1, 1)
    return tangent, handedness


def visible_samples(camera, attributes, triangles, owner, depth, focal, centre, near, tolerance):
    """Interpolate vertex attributes at owned, depth-tested pixel centres.

    Camera coordinates are right, up, forward. Retain overlapping triangle
    hits so the caller can discard ambiguous pixels across all instances.
    """
    p, a = [np.asarray(x, dtype=float) for x in (camera, attributes)]
    faces = np.asarray(triangles)
    z, mask = np.asarray(depth), np.asarray(owner)
    if (p.ndim != 2 or p.shape[1] != 3 or a.ndim != 2 or len(a) != len(p)
            or faces.ndim != 2 or faces.shape[1] != 3 or not faces.size
            or faces.dtype.kind not in 'iu' or faces.min() < 0 or faces.max() >= len(p)
            or z.ndim != 2 or z.shape != mask.shape or mask.dtype != bool
            or np.shape(centre) != (2,) or min(near, tolerance, focal) <= 0
            or not all(np.isfinite(t).all() for t in (p, a, z, centre, [near, tolerance, focal]))):
        raise ValueError("Expected an indexed mesh and aligned ownership and depth maps")
    rows = []
    for face in faces:
        tri = p[face]
        if np.any(tri[:, 2] < near):
            continue
        xy = tri[:, :2] / tri[:, 2:] * [focal, -focal] + np.asarray(centre) - .5
        low = np.maximum(0, np.ceil(xy.min(0)).astype(int))
        high = np.minimum(np.array(z.shape[::-1]) - 1, np.floor(xy.max(0)).astype(int))
        edges = xy[1:] - xy[0]
        if np.any(low > high) or abs(np.linalg.det(edges)) < 1.e-9:
            continue
        y, x = np.where(mask[low[1]:high[1]+1, low[0]:high[0]+1])
        if not x.size:
            continue
        x += low[0]
        y += low[1]
        bc = (np.c_[x, y] - xy[0]) @ np.linalg.inv(edges)
        weights = np.c_[1 - bc.sum(1), bc] / tri[:, 2]
        inverse = weights.sum(1)
        inside = (weights >= 0).all(1)
        distance = np.divide(1., inverse, where=inside, out=np.zeros_like(inverse))
        keep = inside & (np.abs(distance - z[y, x]) < tolerance)
        if keep.any():
            interpolated = (weights[keep] / inverse[keep, None]) @ a[face]
            rows.append(np.c_[x[keep], y[keep], interpolated])
    return np.vstack(rows) if rows else np.empty((0, a.shape[1] + 2))


def compare_axes(native, samples):
    """Compare tangent-space directions. Uppercase marks a negated component."""
    a, b = [np.asarray(x, dtype=float) for x in (native, samples)]
    if (not a.size or a.ndim != 2 or a.shape != b.shape or a.shape[1] != 3
            or not np.isfinite(a).all() or not np.isfinite(b).all()):
        raise ValueError("Expected matching N by 3 inputs")
    norms = [np.linalg.norm(v, axis=1, keepdims=True) for v in (a, b)]
    if any(np.any(n < 1.e-8) for n in norms):
        raise ValueError("Normal direction is undefined")
    product = (a / norms[0]) * (b / norms[1])
    out = {}
    for key, axes in (("xy", [1, 1, 1]), ("xY", [1, -1, 1]),
                      ("Xy", [-1, 1, 1]), ("XY", [-1, -1, 1])):
        degrees = np.degrees(np.arccos(np.clip(product @ axes, -1, 1)))
        out[key] = dict(mean=float(degrees.mean()), median=float(np.median(degrees)),
                        p95=float(np.percentile(degrees, 95)))
    return out


def convert(raw, material, digest):
    """Convert only a dedicated, digest-verified normal map on one material."""
    if (len(raw) < 28 or raw[:8] != b"glTF\x02\0\0\0" or raw[16:20] != b"JSON"
            or struct.unpack_from("<I", raw, 8)[0] != len(raw)):
        raise ValueError("Expected a binary glTF 2 file")
    end = 20 + struct.unpack_from("<I", raw, 12)[0]
    doc = json.loads(raw[20:end])
    buffer, = doc["buffers"]
    if (raw[end + 4:end + 8] != b"BIN\0" or "uri" in buffer
            or end + 8 + struct.unpack_from("<I", raw, end)[0] != len(raw)
            or not 0 <= len(raw) - end - 8 - buffer["byteLength"] < 4):
        raise ValueError("Expected one embedded binary buffer")
    mat, = doc["materials"]
    normal = mat["normalTexture"]
    if mat["name"] != material or normal.get("texCoord", 0) != 0 or "extensions" in normal:
        raise ValueError("Unexpected normal material or UV mapping")
    index = normal["index"]
    if type(index) != int or not 0 <= index < len(doc["textures"]):
        raise ValueError("Invalid normal texture index")
    texture = doc["textures"][index]
    source = texture["source"]
    if type(source) != int or not 0 <= source < len(doc["images"]):
        raise ValueError("Invalid normal image index")
    image = doc["images"][source]
    others = [mat.get(k, {}) for k in ("occlusionTexture", "emissiveTexture")]
    others.extend(mat.get("pbrMetallicRoughness", {}).get(k, {})
                  for k in ("baseColorTexture", "metallicRoughnessTexture"))
    extensions = mat.get("extensions", {})
    if not isinstance(extensions, dict):
        raise ValueError("Invalid material extensions")
    if extensions:
        emission = extensions.get("KHR_materials_emissive_strength", {})
        if not isinstance(emission, dict):
            raise ValueError("Invalid emission extension")
        value = emission.get("emissiveStrength", 1.)
        if (set(extensions) != {"KHR_materials_emissive_strength"} or set(emission) - {"emissiveStrength"}
                or type(value) not in (int, float) or not np.isfinite(value) or value < 0):
            raise ValueError("Unsupported extension on a normal-bearing material")
    if (any(t.get("index") == index for t in others)
            or "extensions" in texture or source < 0 or image.get("mimeType") != "image/png"
            or sum(t.get("source") == source for t in doc["textures"]) != 1):
        raise ValueError("Expected an unshared PNG normal texture")
    view = doc["bufferViews"][image["bufferView"]]
    start = view.get("byteOffset", 0)
    stop = start + view["byteLength"]
    if view["buffer"] != 0 or start < 0 or stop > buffer["byteLength"]:
        raise ValueError("Invalid normal image span")
    binary = raw[end + 8:end + 8 + buffer["byteLength"]]
    data = _checked(binary[start:stop], digest)
    with Image.open(io.BytesIO(data)) as im:
        if im.format != "PNG" or im.mode != "RGBA":
            raise ValueError("Expected an RGBA normal map")
        pixels = np.array(im)
    pixels[..., 1] = 255 - pixels[..., 1]
    encoded = io.BytesIO()
    Image.fromarray(pixels).save(encoded, format="PNG", compress_level=6)
    # Append a separate view so no other accessor, image or offset is affected.
    offset = (len(binary) + 3) & ~3
    payload = encoded.getvalue()
    image["bufferView"] = len(doc["bufferViews"])
    doc["bufferViews"].append(dict(buffer=0, byteOffset=offset, byteLength=len(payload)))
    binary = binary.ljust(offset, b"\0") + payload
    buffer["byteLength"] = len(binary)
    binary += b"\0" * (-len(binary) % 4)
    body = json.dumps(doc, separators=(",", ":"), ensure_ascii=False, allow_nan=False).encode()
    body += b" " * (-len(body) % 4)
    header = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(body) + len(binary), len(body), b"JSON")
    return header + body + struct.pack("<I4s", len(binary), b"BIN\0") + binary


def assemble(baseline, recipe):
    staged = json.loads(_checked((baseline / "staged.json").read_bytes(), recipe["manifest"]))
    files = {}
    for row in recipe["assets"]:
        key = row["path"]
        name = PurePosixPath(key)
        if (name.parts[:1] != ("project",) or name.suffix != ".glb" or ".." in name.parts
                or "\\" in key or ":" in key or name.as_posix() != key or key in files
                or not (baseline / key).resolve().is_relative_to((baseline / "project").resolve())
                or staged.get(key) != row["source"]):
            raise ValueError("Unexpected project path or source digest")
        raw = _checked((baseline / key).read_bytes(), staged[key])
        # The original single-material receipts bind both fields at the top
        # level. A survey may instead bind one material per immutable input.
        binding = recipe if "material" in recipe or "texture" in recipe else row
        if (not binding.get("material") or not binding.get("texture")
                or any(row.get(k, binding[k]) != binding[k] for k in ("material", "texture"))):
            raise ValueError("Inconsistent material or texture evidence")
        data = convert(raw, binding["material"], binding["texture"])
        files[key] = _checked(data, row["output"])
        staged[key] = hashlib.sha256(data).hexdigest()
    if not files:
        raise ValueError("Expected at least one proven binding")
    files["staged.json"] = _checked(_json(staged), recipe["finalManifest"])
    return files


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "receipt", "destination"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    files = assemble(args.baseline, json.loads(args.receipt.read_bytes())["recipe"])
    args.destination.mkdir()
    for key, data in files.items():
        path = args.destination / key
        path.parent.mkdir(parents=True, exist_ok=True)
        with path.open("xb") as stream:
            stream.write(data)


if __name__ == "__main__":
    main()
