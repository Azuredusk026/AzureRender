"""Bind Unity baked probes by identity and pack linear, engine-oriented cube faces."""
from __future__ import annotations

from collections import defaultdict
from dataclasses import dataclass
from hashlib import sha256
import io
import re
import struct
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image
import yaml

from unity_mesh import position, vector
from unity_source import LOADER, Object, local


CUBEMAPS = "m_BakedReflectionProbeCubemaps"
PROBE_IDS = "m_BakedReflectionProbes"


@dataclass
class ProbeSource:
    owner: Object
    field: str
    ref: dict
    table: dict | None = None
    association: str = ""


def _texture_id(ref):
    if not isinstance(ref, dict) or not isinstance(ref.get("guid"), str) or not ref["guid"]:
        return None
    if not re.fullmatch(r"-?[1-9][0-9]{0,19}", local(ref)):
        return None
    return ref["guid"].lower(), local(ref)


def _wrong_scene(project, scenes, data):
    scene = data.get("m_Scene", {})
    if not isinstance(scene, dict):
        return "m_Scene"
    for field, value in (("m_Scene", scene.get("guid", "")), ("m_SceneGUID", data.get("m_SceneGUID", ""))):
        guid = str(value).lower()
        if guid not in ("", "0" * 32) and project.paths.get(guid) not in scenes:
            return field
    return None


def _target(identity, project, scenes):
    if not isinstance(identity, dict):
        return None
    if "fileID" in identity:
        if "targetObject" in identity or "targetPrefab" in identity:
            return None
        if "guid" in identity and project.paths.get(str(identity["guid"]).lower()) not in scenes:
            return None
        return local(identity)
    part = str(identity.get("targetObject", "0"))
    instance = str(identity.get("targetPrefab", "0"))
    return part if instance == "0" else instance + "-" + part


def reflection_sources(compiler, probes, tables):
    """Resolve all proposals before binding any, including repeated prefab instances."""
    project = compiler.project
    sources = {}
    baked = set()
    by_texture = defaultdict(list)
    for key in probes:
        probe = compiler.docs[key]
        if str(probe.data.get("m_Mode", 0)) == "0":
            baked.add(key)
        for field in ("m_CustomBakedTexture", "m_BakedTexture"):
            ref = probe.data.get(field)
            if ref and not isinstance(ref, dict):
                raise ValueError(f"Expected a texture reference at {probe.source_id}.{field}")
            if local(ref) != "0":
                sources[key] = ProbeSource(probe, field, ref)
                texture = _texture_id(ref)
                if key in baked and texture:
                    by_texture[texture].append(key)
                break

    scenes = {obj.path for obj in compiler.docs.values() if obj.path.suffix.lower() == ".unity"} if tables else set()
    proposals = defaultdict(list)
    for obj, record in tables:
        refs = obj.data.get(CUBEMAPS, [])
        ids = obj.data.get(PROBE_IDS, [])
        summary = record["reflectionProbeTable"] = {"rows": len(refs) if isinstance(refs, list) else 0, "applied": 0}
        if not isinstance(refs, list) or not isinstance(ids, list) or (PROBE_IDS in obj.data and len(ids) != len(refs)):
            project.warning(obj, PROBE_IDS, "baked-probe-table-requires-one-identity-per-cubemap")
            continue
        wrong_scene = _wrong_scene(project, scenes, obj.data)
        if wrong_scene:
            project.warning(obj, wrong_scene, "baked-probe-table-scene-mismatch")
            continue
        for index, ref in enumerate(refs):
            field = f"{CUBEMAPS}[{index}]"
            texture = _texture_id(ref)
            if texture is None:
                project.warning(obj, field, "baked-probe-requires-external-texture-reference")
                # Even a broken row claims its explicit target. Check duplicates first.
                if not ids:
                    continue
                ref = {}
            matches = by_texture.get(texture, [])
            if ids:
                key = _target(ids[index], project, scenes)
                if key not in probes:
                    project.warning(obj, f"{PROBE_IDS}[{index}]", "unresolved-baked-probe-identity")
                    continue
                method = "identity"
            elif len(matches) == 1:
                key, method = matches[0], "texture-reference"
            elif len(tables) == len(refs) == len(baked) == 1:
                key, method = next(iter(baked)), "single-baked-probe"
            else:
                project.warning(obj, field, "ambiguous-baked-probe-requires-explicit-identities")
                continue
            if key not in baked:
                project.warning(obj, field, "baked-probe-target-requires-baked-mode")
                continue
            proposals[key].append(ProbeSource(obj, field, ref, summary, method))

    for key, rows in proposals.items():
        if len(rows) != 1:
            for row in rows:
                project.warning(row.owner, row.field, "duplicate-baked-probe-identity")
            continue
        row = rows[0]
        if not row.ref:
            continue
        if key in sources:
            if _texture_id(sources[key].ref) != _texture_id(row.ref):
                project.warning(row.owner, row.field, "baked-probe-conflicts-with-direct-texture")
                continue
            sources[key].table = row.table
        else:
            sources[key] = row
        probes[key]["bakedSource"] = {"source": project.relative(row.owner.path), "fileID": row.owner.source_id,
                                     "field": row.field, "association": row.association}
    for key in probes:
        if key not in sources:
            project.warning(compiler.docs[key], "m_BakedTexture", "unassigned-reflection-texture")
    return sources


def probe_binding(project, obj, world, uri):
    data = obj.data
    size = np.array(vector(data.get("m_BoxSize", {}), "xyz", [1]*3))
    center = (world @ [*position(data.get("m_BoxOffset", {})), 1])[:3]
    extent = np.abs(world[:3, :3]) @ size * .5
    intensity = float(data.get("m_IntensityMultiplier", 1))
    blend = float(data.get("m_BlendDistance", 0))
    values = np.array([*center, *extent, *world[:3, 3], intensity, blend])
    if (not np.isfinite(values).all() or np.any(np.abs(values) > np.finfo(np.float32).max)
            or np.any(size <= 0) or np.any(extent.astype(np.float32) <= 0) or intensity < 0 or blend < 0):
        raise ValueError(f"Invalid reflection probe volume or radiance at {project.relative(obj.path)}#{obj.source_id}")
    if not np.allclose(np.abs(world[:3, :3]).sum(axis=0), np.linalg.norm(world[:3, :3], axis=0)):
        project.warning(obj, "m_BoxSize", "rotated-probe-box-enclosed-in-world-AABB")
    return {"version": 2, "texture": uri, "center": center.tolist(), "halfExtents": extent.tolist(),
            "capturePosition": world[:3, 3].tolist(), "intensity": intensity,
            "boxProjection": str(data.get("m_BoxProjection", 0)) == "1", "blendDistance": blend}


def probe_field(compiler, entries):
    """Build a stable field for enabled probes. The fallback contributes no local reflection."""
    from unity_octahedral import encode_octahedral

    def order(entry):
        obj, record = entry
        importance = int(obj.data.get("m_Importance", 0))
        volume = float(np.prod(record["binding"]["halfExtents"]))
        return -importance, volume, record["probeID"]

    ordered = sorted(entries, key=order)
    if len(ordered) > 32:
        compiler.project.warning(ordered[32][0], "m_Importance", "reflection-field-exceeds-32-probes")
        ordered = ordered[:32]
    layers, volumes = {}, []
    identity = np.eye(3)
    for obj, record in ordered:
        binding = record["binding"]
        layer = layers.setdefault(binding["texture"], len(layers))
        world_to_local = np.column_stack((identity, -np.array(binding["center"])))
        offset = np.subtract(binding["capturePosition"], binding["center"])
        if np.any(np.abs(offset) > np.finfo(np.float32).max):
            raise ValueError("Reflection capture offset is outside float range")
        # A zero-width source uses a hard edge. Bound its reciprocal so all
        # shader products stay finite even at sub-millimetre scene scales.
        width = max(1e-6, binding["blendDistance"])
        item = dict(arrayLayer=layer, shape="box", projection=binding["boxProjection"],
                    intensity=binding["intensity"], fade=1., luminanceSH=[0, 0, 0, 1],
                    halfExtents=binding["halfExtents"], worldToLocal=world_to_local.tolist(),
                    inverseBlendWidths=[1/width]*3)
        if item["projection"] and np.any(offset):
            item["captureOffset"] = offset.tolist()
        volumes.append(item)
    with tempfile.TemporaryDirectory(dir=compiler.output) as scratch:
        fallback = Path(scratch) / "outside.azenv"
        fallback.write_bytes(struct.pack("<8sIII", b"AZENV001", 2, 1, 1) + bytes(16))
        images = [compiler.output / uri.removeprefix("assets:/") for uri in layers]
        try:
            payload = encode_octahedral([*images, fallback])
        except ValueError:
            compiler.project.warning(ordered[0][0], "m_BakedTexture", "reflection-array-source-incompatible")
            compiler.environment.append({"type": "ReflectionProbeField", "diagnostic": "reflection-array-source-incompatible",
                                         "probeIDs": [record["probeID"] for _, record in ordered]})
            return ordered[0][1]["binding"]
    name = "reflections-" + sha256(payload).hexdigest()[:20] + ".azoa"
    (compiler.output / name).write_bytes(payload)
    for i, (_, record) in enumerate(ordered):
        record.update(fieldIndex=i, arrayLayer=volumes[i]["arrayLayer"])
    field = dict(schemaVersion=1, worldToField=identity.tolist(), defaultLayer=len(layers),
                 defaultLuminanceSH=[0, 0, 0, 1], adaptation=0, intensity=1, probes=volumes)
    return {"version": 4, "texture": "assets:/" + name, "field": field}


# Tile positions in Unity order +X, -X, +Y, -Y, +Z, -Z, measured from the top left.
_LAYOUTS = {
    (6, 1): ("horizontal-strip", tuple((x, 0) for x in range(6))),
    (1, 6): ("vertical-strip", tuple((0, y) for y in range(6))),
    (4, 3): ("horizontal-cross", ((2, 1), (0, 1), (1, 0), (1, 2), (1, 1), (3, 1))),
    (3, 4): ("vertical-cross", ((2, 1), (0, 1), (1, 0), (1, 2), (1, 1), (1, 3))),
}


def _environment_buffer(width, height, *, cube):
    layers = 6 if cube else 1
    payload = bytearray(20 + layers * width * height * 8)
    struct.pack_into("<8sIII", payload, 0, b"AZENV002" if cube else b"AZENV001", width, height, 1)
    return payload, np.frombuffer(payload, dtype="<f2", offset=20).reshape(layers, height, width, 4)


def _cube(image, side, layout, tiles, srgb):
    # EnvironmentAsset.cpp uses a top-left DDS face basis. Reflecting world Z
    # swaps the Z faces, reverses U on X/Z and reverses V on the Y caps.
    values = np.arange(256, dtype=np.float32) / 255
    rgb = np.where(values <= .04045, values/12.92, ((values+.055)/1.055)**2.4) if srgb else values
    payload, faces = _environment_buffer(side, side, cube=True)
    for face, source in enumerate((0, 1, 2, 3, 5, 4)):
        col, row = tiles[source]
        tile = image.crop((col*side, row*side, (col+1)*side, (row+1)*side))
        pixels = np.asarray(tile.convert("RGBA"))
        if layout == "vertical-cross" and source == 5:
            pixels = pixels[::-1, ::-1]  # The bottom flap folds back over -Y.
        pixels = pixels[::-1] if face in (2, 3) else pixels[:, ::-1]
        faces[face, ..., :3] = rgb[pixels[..., :3]]
        faces[face, ..., 3] = values[pixels[..., 3]]
    return payload


def _has_cicp(raw):
    # Some Pillow versions discard PNG cICP. Inspect chunk names, never pixel bytes.
    offset = 8
    while offset + 12 <= len(raw):
        size, kind = struct.unpack_from(">I4s", raw, offset)
        if kind == b"cICP":
            return True
        if kind == b"IDAT":
            break
        offset += size + 12
    return False


def _color_space(image, importer, raw):
    mip = importer.get("mipmaps", {})
    if not isinstance(mip, dict):
        return None
    flags = [str(data["sRGBTexture"]) for data in (importer, mip) if "sRGBTexture" in data]
    if not flags:
        flags = ["0" if value == "1" else "1" if value == "0" else "?"
                 for value in (str(data["linearTexture"]) for data in (importer, mip) if "linearTexture" in data)]
    if any(v not in ("0", "1") for v in flags) or len(set(flags)) > 1:
        return None
    info = image.info
    if "icc_profile" in info or (image.format == "PNG" and _has_cicp(raw)):
        return None
    if "chromaticity" in info and not np.allclose(info["chromaticity"],
            (.3127, .329, .64, .33, .3, .6, .15, .06), atol=.0001):
        return None
    srgb = not flags or flags[0] == "1"
    if ("srgb" in info and not srgb) or ("gamma" in info and abs(info["gamma"] - (.45455 if srgb else 1)) > .001):
        return None
    return "srgb" if srgb else "linear"


def _hdr_size(raw):
    """Read the RGBE resolution or OpenEXR data window without decoding radiance."""
    if raw.startswith((b"#?RADIANCE", b"#?RGBE")):
        match = re.search(rb"\r?\n\r?\n-Y\s+(\d{1,9})\s+\+X\s+(\d{1,9})\s*\n", raw[:65536])
        if match:
            return int(match[2]), int(match[1])
    elif raw.startswith(b"\x76\x2f\x31\x01"):
        # Skip length-delimited attributes. A preview can contain arbitrary bytes.
        offset = 8
        while offset < min(len(raw), 1024 * 1024):
            end = raw.find(b"\0", offset, offset+256)
            if end <= offset:
                break
            kind = raw.find(b"\0", end+1, end+257)
            if kind <= end+1 or kind+5 > len(raw):
                break
            size, = struct.unpack_from("<I", raw, kind+1)
            if kind+5+size > len(raw):
                break
            if raw[offset:end] == b"dataWindow" and raw[end+1:kind] == b"box2i" and size == 16:
                x0, y0, x1, y1 = struct.unpack_from("<4i", raw, kind+5)
                return x1-x0+1, y1-y0+1
            offset = kind+5+size
    return None


def _within_budget(width, height):
    # Same limits as ImageCodec.cpp after expansion to linear float RGBA.
    return 0 < width <= 8192 and 0 < height <= 8192 and width * height <= 16 * 1024 * 1024


def _image_payload(raw, image, importer, ref, details):
    width, height = image.size
    if not _within_budget(width, height):
        return None, "probe-image-exceeds-8192-axis-or-16M-pixels"
    shape = str(importer.get("textureShape", ""))
    mode = str(importer.get("generateCubemap", ""))
    panorama = width == 2 * height
    if panorama:
        if shape not in ("", "1", "2") or mode not in ("", "0", "2", "6"):
            return None, "probe-panorama-requires-latlong-or-auto-layout"
        details["layout"] = "equirectangular"
    else:
        # A generic 2D strip can also be a LUT. Require positive cube evidence.
        cube = shape == "2" or mode == "5" or local(ref) == "8900000"
        if not cube or shape not in ("", "2") or mode not in ("", "0", "5", "6"):
            return None, "probe-image-requires-cubemap-layout-conversion"
        for (cols, rows), (layout, tiles) in _LAYOUTS.items():
            side = width // cols
            if side > 0 and (width, height) == (cols * side, rows * side):
                break
        else:
            return None, "probe-cubemap-requires-six-square-faces-in-strip-or-cross"
        details.update(layout=layout, faceSize=side)

    if getattr(image, "n_frames", 1) != 1 or image.getexif().get(274, 1) != 1:
        return None, "probe-image-requires-one-top-left-oriented-frame"
    color = _color_space(image, importer, raw)
    if color is None or image.mode == "CMYK":
        return None, "probe-color-space-requires-unambiguous-srgb-or-linear-rgb"
    details["inputColorSpace"] = color
    if panorama and color == "srgb":
        image.load()
        return raw, None
    # Pillow decodes 16-bit RGB PNG as 8-bit. Never silently quantize it.
    if image.mode not in ("RGB", "RGBA", "L", "LA", "P") or (image.format == "PNG" and raw[24] > 8):
        return None, "probe-conversion-requires-eight-bit-rgb-or-hdr-panorama"
    if panorama:
        # The native byte-image reader applies sRGB decoding; keep linear data linear.
        payload, planes = _environment_buffer(width, height, cube=False)
        np.divide(np.asarray(image.convert("RGBA")), 255, dtype=np.float32, out=planes[0])
        return payload, None
    return _cube(image, side, layout, tiles, color == "srgb"), None


def probe_texture(compiler, obj, ref, field="m_BakedTexture", record=None, *, global_environment=False):
    project = compiler.project
    if not _texture_id(ref):
        project.warning(obj, field, "probe-requires-external-texture-reference")
        return None
    path = project.resolve(ref)
    ext = path.suffix.lower()
    if ext not in (".png", ".jpeg", ".jpg", ".hdr", ".exr"):
        project.warning(obj, field, "unsupported-reflection-texture-format")
        return None
    try:
        meta = yaml.load(project.read(path.with_suffix(path.suffix + ".meta")), Loader=LOADER)
    except yaml.YAMLError as error:
        raise ValueError("Invalid texture metadata: " + project.relative(path)) from error
    importer = meta.get("TextureImporter", {}) if isinstance(meta, dict) else None
    if not isinstance(importer, dict):
        project.warning(obj, field, "probe-image-requires-valid-texture-importer-settings")
        return None
    # A sprite and its texture share the GUID. Only the image main object is usable.
    declared = str(importer.get("mainObjectFileID", meta.get("mainObjectFileID", "0")))
    image_ids = (declared,) if declared != "0" else ("2800000", "8900000")
    if local(ref) not in image_ids:
        project.warning(obj, field, "probe-texture-requires-matching-image-fileID")
        return None
    raw = project.read(path)
    if not raw or len(raw) > 64 * 1024 * 1024:
        raise ValueError("Reflection image is empty or exceeds 64 MiB: " + project.relative(path))
    details = {"source": project.relative(path), "fileID": local(ref)}
    if record is not None:
        record["textureSource"] = details
    if ext in (".hdr", ".exr"):
        # Keep the original floating-point bytes for the native HDR/EXR decoder.
        size = _hdr_size(raw)
        if not size or size[0] != 2 * size[1]:
            project.warning(obj, field, "probe-hdr-requires-2-to-1-panorama")
            return None
        if not _within_budget(*size):
            project.warning(obj, field, "probe-image-exceeds-8192-axis-or-16M-pixels")
            return None
        details.update(layout="native-hdr", inputColorSpace="linear")
        payload = raw
    else:
        try:
            with Image.open(io.BytesIO(raw), formats=("PNG", "JPEG")) as image:
                payload, issue = _image_payload(raw, image, importer, ref, details)
        except (OSError, Image.DecompressionBombError) as error:
            raise ValueError("Invalid reflection image: " + project.relative(path)) from error
        if issue:
            project.warning(obj, field, issue)
            return None
        if global_environment and "faceSize" in details:
            # Local probes accept AZENV002. The global environment is sampled
            # by longitude/latitude, including when the original is a cubemap.
            from unity_octahedral import project_cube_panorama
            side = details["faceSize"]
            width, height = 4*side, 2*side
            if not _within_budget(width, height):
                raise ValueError("Global panorama exceeds environment pixel budget")
            faces = np.frombuffer(payload, dtype="<f2", offset=20).reshape(6, side, side, 4)
            payload, planes = _environment_buffer(width, height, cube=False)
            project_cube_panorama(faces, planes[0])
        if payload is not raw:
            ext = ".azenv"
    if global_environment:
        details["outputLayout"] = "equirectangular"
    name = "environment-" + sha256(payload).hexdigest()[:20] + ext
    (compiler.output / name).write_bytes(payload)
    return "assets:/" + name
