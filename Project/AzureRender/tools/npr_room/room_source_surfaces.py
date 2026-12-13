"""Stage captured opaque surfaces using the engine's scene-lit diffuse profile."""

from collections import defaultdict
from hashlib import sha256
import json
import math
from pathlib import Path
import shutil
import tempfile
from uuid import NAMESPACE_URL, UUID, uuid5

import numpy as np
from PIL import Image

from tools.npr_room.captured_room_materials import captured_base
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import staging_metadata, write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_surfaces import mounted_assets
from tools.npr_room.skinned_mesh_export import UnityScene


def unit(value):
    if type(value) not in (float, int) or not math.isfinite(value) or not 0 <= value <= 1:
        raise ValueError("Source surface parameter requires a finite normalized value")
    return value


def shadow_inputs(values, colors, authored):
    if (values.get("_UseShadow") != 1 or authored.get("_ShadowColorType") != 0
            or authored.get("_ShadowReceive") != 1):
        raise ValueError("Source surface requires a receiving multiply shadow")
    color = colors["_ShadowColor"]
    weight = unit(values["_ShadowStrength"]) * unit(color["a"])
    return {"border": unit(authored["_ShadowBorder"]), "blur": unit(authored["_ShadowBlur"]),
            "color": [round(1 - weight * (1 - unit(color[key])), 12) for key in "rgb"],
            "strength": values["_ShadowStrength"], "rgba": [color[key] for key in "rgba"]}


def shadow_textures(shade):
    x = np.linspace(0, 1, 256)
    border, blur = shade["border"], shade["blur"]
    if blur:
        t = np.clip((x - (border - blur / 2)) / blur, 0, 1)
        coverage = t * t * (3 - 2*t)
    else:
        coverage = x >= border
    ramp = np.full((1, 256, 4), 255, dtype=np.uint8)
    ramp[0, :, 3] = np.rint(coverage * 255)

    return Image.fromarray(ramp), shadow_strip(16, lambda linear: linear * shade["color"])


def shadow_strip(n, response):
    """Encode a linear RGB response for sampleShadowColorLut's sRGB strip layout."""
    if type(n) is not int or not 2 <= n <= 64:
        raise ValueError("Expected a shadow strip dimension from 2 to 64")
    axis = np.linspace(0, 1, n)
    red = np.broadcast_to(np.tile(axis, n), (n, n*n))
    green = np.broadcast_to(axis[:, None], (n, n*n))
    blue = np.broadcast_to(np.repeat(axis, n), (n, n*n))
    codes = np.stack((red, green, blue), axis=-1)
    linear = np.asarray(response(np.where(codes <= .04045, codes / 12.92, ((codes + .055) / 1.055)**2.4)))
    if (linear.shape != codes.shape or not np.isfinite(linear).all()
            or np.any(linear < 0) or np.any(linear > 1)):
        raise ValueError("Expected finite normalized shadow RGB values for every input")
    encoded = np.where(linear <= .0031308, 12.92 * linear, 1.055 * linear**(1/2.4) - .055)
    cube = np.full((n, n*n, 4), 255, dtype=np.uint8)
    cube[..., :3] = np.rint(encoded * 255)
    return Image.fromarray(cube)


def source_material(path, name, checksum):
    if digest(path) != checksum:
        raise ValueError(f"Source material identity differs: {path}")
    source = UnityScene(path)
    identity, = [key for key, row in source.documents.items() if row[0] == 21]
    doc = source.read(identity)
    if doc["m_Name"] != name or doc["m_Parent"]["fileID"]:
        raise ValueError(f"Source material must be the captured independent material: {path}")
    props = doc["m_SavedProperties"]
    return {key: value for row in props["m_Floats"] for key, value in row.items()}


def scene_bands(authored):
    """Translate authored light limits and per-pixel light response."""
    minimum = unit(authored["_LightMinLimit"])
    maximum = unit(authored["_LightMaxLimit"])
    unlit = unit(authored["_AsUnlit"])
    if not 0 < maximum or minimum > maximum:
        raise ValueError("Invalid opaque material light limits")
    return {"schemaVersion": 1, "minimum": minimum, "maximum": maximum,
            "unlitMix": unlit, "additionalWeight": 1 - unlit}


def install(assets, level, frame, catalog, spec):
    """Map configured source renderers onto existing material slots."""
    records = json.loads(frame.read_bytes())["renderers"]
    images = defaultdict(list)
    for guid, data in json.loads(catalog.read_bytes())["slots"].items():
        images[Path(data["source"]).stem].append((guid, data))
    output = assets / "source-surfaces"
    if output.exists():
        raise FileExistsError(output)
    mounted = mounted_assets(assets)
    nodes = {node["id"]: node for node in level["nodes"]}
    proofs, targets, installed = [], set(), {}
    with tempfile.TemporaryDirectory(prefix="source-surfaces-", dir=assets) as temp:
        folder = Path(temp) / output.name
        folder.mkdir()

        def image_asset(item):
            guid, info = item
            asset = str(UUID(hex=guid))
            origin = (catalog.parent / info["media"]).resolve(strict=True)
            if (not origin.is_relative_to(catalog.parent.resolve()) or info["srgb"] is not True
                    or origin.suffix.lower() != ".png" or digest(origin) != info["sha256"]):
                raise ValueError(f"Captured sRGB image identity differs: {origin}")
            target = mounted.get(asset, folder / (guid + ".png"))
            if not target.exists():
                shutil.copyfile(origin, target)
                staging_metadata(target, guid, [], retain_source_snapshot=False)
            if digest(target) != info["sha256"]:
                raise ValueError(f"Mounted image identity differs: {target}")
            return asset, info["sha256"]

        for entry in spec:
            node = nodes[entry["node"]]
            target = (node["id"], entry["targetSlot"])
            if target in targets:
                raise ValueError(f"Repeated source surface target: {target}")
            targets.add(target)
            matches = [row for row in records if row["path"] == entry["sourcePath"] and row["enabled"] and row["visible"]]
            source, = [row for renderer in matches for row in renderer["materials"] if row["slot"] == entry["sourceSlot"]]
            if source["shader"] != "lilToon" or source["renderQueue"] != 2000:
                raise ValueError("Captured surface needs opaque lilToon")
            signature = sha256(json.dumps(source, sort_keys=True).encode()).hexdigest()
            key = (signature, entry["materialSHA256"])
            if key not in installed:
                raw = source_material(Path(entry["materialFile"]), source["name"], key[1])
                floats = {row["name"]: row["value"] for row in source["floats"]}
                colors = {row["name"]: row["value"] for row in source["colors"]}
                shade = shadow_inputs(floats, colors, raw)
                base, image, error = captured_base(source, images)
                if error or image is None:
                    raise ValueError(error or "Captured shadow surface requires its base texture")
                identity = uuid5(NAMESPACE_URL, "room-source-surface:" + ":".join(key))
                material_textures = {}
                input_hashes = {}

                def texture(asset, usage):
                    index = len(material_textures)
                    material_textures[str(index)] = {"asset": asset, "usage": usage}
                    return index

                def generated(image_data, name, usage):
                    asset = uuid5(identity, name)
                    target = folder / (asset.hex + ".png")
                    image_data.save(target)
                    staging_metadata(target, asset.hex, [], retain_source_snapshot=False)
                    return texture(str(asset), usage)

                asset, input_hashes["albedo"] = image_asset(image)
                base_index = texture(asset, "albedo")
                ramp_image, lut_image = shadow_textures(shade)
                ramp = generated(ramp_image, "first-band", "linear")
                lut = generated(lut_image, "shadow-tint", "albedo")
                if floats.get("_Cull", 2) not in (0, 2):
                    raise ValueError("Captured shadow surface culling is unsupported")
                reflected = bool(floats.get("_UseReflection", 0))
                profile = {"schemaVersion": 2, "class": "generic", "features": ["diffuse-ramp"],
                           "diffuseRamp": {"schemaVersion": 1, "texture": ramp},
                           "shadowColorLut": {"schemaVersion": 1, "texture": lut, "flipV": False},
                           "styleParameters": [1, 1, int(reflected), 0],
                           "nprDiffuse": {"schemaVersion": 1, "shadowScale": 1,
                                          "lightingInputs": "host-scene-radiance", "shadowMask": "none", "baseAo": "one",
                                          "mainRamp": {"schemaVersion": 1, "bias": 0}}}
                surface = {"name": source["name"], "doubleSided": floats.get("_Cull", 2) == 0,
                           "pbrMetallicRoughness": {"baseColorFactor": base, "baseColorTexture": {"index": base_index},
                                                   "metallicFactor": 0, "roughnessFactor": 1-unit(floats["_Smoothness"])},
                           "extras": {"azureRenderMaterial": profile}}
                if floats.get("_UseEmission", 0):
                    emission, = [row for row in source["textures"] if row["name"] == "_EmissionMap"]
                    image, = images[emission["texture"]]
                    if emission["scale"] != dict(x=1, y=1) or emission["offset"] != dict(x=0, y=0):
                        raise ValueError("Captured emission texture requires its UV transform")
                    value = colors["_EmissionColor"]
                    weight = unit(value["a"]) * unit(floats["_EmissionBlend"])
                    emission_id, input_hashes["emissive"] = image_asset(image)
                    surface["emissiveFactor"] = [unit(value[channel]) * weight for channel in "rgb"]
                    surface["emissiveTexture"] = {"index": texture(emission_id, "emissive")}
                document = {"schemaVersion": 3, "typeId": "azure.profile", "parameters": {},
                            "textures": material_textures, "surface": {"asset": {"version": "2.0"},
                                "textures": [{"source": index} for index in range(len(material_textures))],
                                "materials": [surface]}}
                path = folder / (identity.hex + ".azurematerial")
                write(path, document)
                staging_metadata(path, identity.hex, sorted({row["asset"] for row in material_textures.values()}),
                                 retain_source_snapshot=False)
                installed[key] = {"asset": str(identity), "material": source["name"], "generatedSHA256": digest(path),
                                  "sourceMaterialSHA256": key[1], "images": input_hashes, "firstBand": shade,
                                  "emission": surface.get("emissiveFactor"), "sourceAsUnlit": floats.get("_AsUnlit"),
                                  "sourceLightMax": floats.get("_LightMaxLimit"), "sourceReflection": reflected}
            proofs.append(installed[key] | {"node": target[0], "slot": target[1], "sourcePath": entry["sourcePath"],
                                          "previous": node.get("materialSlots", {}).get(target[1])})
        publish_directory(folder, output)
    for proof in proofs:
        nodes[proof["node"]].setdefault("materialSlots", {})[proof["slot"]] = proof["asset"]
    return {"schemaVersion": 1, "sourceFrameSHA256": digest(frame), "bindings": proofs,
            "generatedMaterials": len(installed)}
