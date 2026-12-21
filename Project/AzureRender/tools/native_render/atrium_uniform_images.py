"""Reduce uniform embedded RGBA maps on single-material glTF inputs."""
from copy import deepcopy
from functools import lru_cache
import hashlib
from io import BytesIO

from PIL import Image
from PIL.PngImagePlugin import PngInfo

from ..retarget_animation import read_glb
from .atrium_surface_layers import pack


@lru_cache(maxsize=128)
def constant_image(encoded):
    # Avoid reducing a 16-bit or paletted input via an implicit conversion.
    if (len(encoded) > 32768 or encoded[:8] != b"\x89PNG\r\n\x1a\n" or encoded[12:16] != b"IHDR"
            or encoded[24:26] != b"\x08\x06"):
        return None
    with Image.open(BytesIO(encoded)) as image:
        w, h = image.size
        if (image.format != "PNG" or image.mode != "RGBA" or image.n_frames != 1
                or w < 256 or h < 256 or w > 4096 or h > 4096
                or image.info.keys() - {"srgb", "gamma", "chromaticity", "exif", "dpi"}):
            return None
        values = image.getextrema()
        if any(low != high for low, high in values):
            return None
        metadata = PngInfo()
        # Preserve transfer and primary information without copying EXIF thumbnails.
        offset = 8
        while offset + 12 <= len(encoded):
            n = int.from_bytes(encoded[offset:offset+4], "big")
            tag = encoded[offset+4:offset+8]
            if tag in (b"sRGB", b"gAMA", b"cHRM"):
                metadata.add(tag, encoded[offset+8:offset+8+n])
            if tag == b"IDAT":
                break
            offset += n + 12
        rgba = tuple(a for a, _ in values)
    out = BytesIO()
    Image.new("RGBA", (2, 2), rgba).save(out, format="PNG", pnginfo=metadata)
    return w, h, rgba, out.getvalue()


ROLES = ("emissive", "normal", "metallicRoughness")


def _index(items, index):
    if type(index) is not int or not 0 <= index < len(items):
        raise ValueError("Invalid glTF index")
    return items[index]


def compact(doc, payload, roles=ROLES):
    """Require unique references and keep the original sampler and all non-image data."""
    if type(roles) not in (tuple, list, set, frozenset) or set(roles) - set(ROLES):
        raise ValueError("Specify ordinary non-color texture roles")
    if len(doc.get("materials", [])) != 1 or doc.get("extensionsUsed") or doc.get("extensionsRequired"):
        return None
    material, = doc["materials"]
    if material.get("extras") or material.get("extensions") or material.get("alphaMode", "OPAQUE") == "BLEND":
        return None
    surface = material.get("pbrMetallicRoughness", {})
    if surface.get("extensions") or surface.get("extras"):
        return None
    candidates = {key: obj.get(key + "Texture", {}) for key, obj in (
        ("emissive", material), ("normal", material), ("metallicRoughness", surface))}
    refs = [item["index"] for item in [*candidates.values(), material.get("occlusionTexture", {}),
             surface.get("baseColorTexture", {})] if "index" in item]
    textures = doc.get("textures", [])
    sources = [t.get("source") for t in textures]
    result, data = deepcopy(doc), payload
    changes = []
    for role, link in candidates.items():
        index = link.get("index")
        if role not in roles or index is None or refs.count(index) != 1 or link.get("extras") or link.get("extensions"):
            continue
        source = _index(sources, index)
        if source is None or sources.count(source) != 1 or set(textures[index]) - {"source", "sampler", "name"}:
            continue
        image = _index(result["images"], source)
        if image.get("mimeType") != "image/png" or set(image) - {"bufferView", "mimeType", "name"}:
            continue
        view = _index(doc["bufferViews"], image["bufferView"])
        n = view["byteLength"]
        if (view["buffer"] != 0 or set(view) - {"byteLength", "buffer", "byteOffset"}
                or type(n) is not int or n > 32768):
            continue
        start = view.get("byteOffset", 0)
        if type(start) is not int or start < 0 or n <= 0 or start + n > len(payload):
            raise ValueError("Embedded image outside buffer")
        raw = payload[start:start+n]
        uniform = constant_image(raw)
        if not uniform:
            continue
        w, h, rgba, encoded = uniform
        if role == "normal" and rgba != (128, 128, 255, 255):
            continue
        if role == "emissive" and rgba != (0, 0, 0, 255):
            continue
        data += b"\0" * (-len(data) % 4)
        image["bufferView"] = len(result["bufferViews"])
        result["bufferViews"].append(dict(buffer=0, byteOffset=len(data), byteLength=len(encoded)))
        data += encoded
        changes.append(dict(role=role, image=source, extent=[w, h], pixel=list(rgba), before=hashlib.sha256(raw).hexdigest(),
                            after=hashlib.sha256(encoded).hexdigest(), decodedBytesSaved=4 * (w*h - 4)))
    return (pack(result, data), changes) if changes else None


def derive(path, roles=ROLES):
    """Return new GLB bytes and per-texture receipts or None, without writing files."""
    doc, chunks = read_glb(path)
    if ([kind for kind, _ in chunks] != [0x4E4F534A, 0x004E4942] or len(doc.get("buffers", [])) != 1
            or set(doc["buffers"][0]) != {"byteLength"}):
        return None
    n = doc["buffers"][0]["byteLength"]
    if type(n) is not int or not 0 < n <= len(chunks[1][1]) <= n + 3:
        raise ValueError("Invalid glTF buffer size")
    return compact(doc, chunks[1][1][:n], roles)
