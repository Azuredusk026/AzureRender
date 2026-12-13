"""Preview the portrait material adjustments on a staged night package."""

import argparse
import io
import json
from pathlib import Path
import uuid

import numpy as np

from tools.npr_room.room_night import digest
from tools.npr_room.room_night_finish import PALETTE
from tools.npr_room.room_relight import BODY, FACE, HAIR, OUTFIT, apply, encode, material_path, update
from tools.npr_room.room_source_surfaces import shadow_strip


FACE_LUT = "9e60ffcd-9f7c-5e6d-af24-28907b4d7b80"
FACE_RAMP = "8018369f-8f09-5f4f-b88e-035c844f51a1"
BODY_RAMP = "f670e14a-716b-5a2c-96f6-2a873d618336"
BODY_LUT = "18337e25-6797-5831-a337-3de2f93bfa86"
VARIANT = uuid.uuid5(uuid.NAMESPACE_URL, "azure:shadow:portrait-contrast-v1")


def fade(lo, hi, x):
    t = np.clip((x - lo) / (hi - lo), 0, 1)
    return t * t * (3 - 2*t)


def response(linear):
    """Vary shadow density by linear albedo without changing the geometric ramp."""
    luma = linear @ [.2126, .7152, .0722]
    # Preserve dark lines, bright planes and the top of the red channel.
    middle = fade(.49, .69, luma) * (1 - fade(.75, .845, luma))
    middle *= 1 - fade(.935, 1., linear[..., 0])
    base = np.array([.617, .68, .91])
    dense = np.array([.125, .14, .39])
    return linear * (base + middle[..., None] * (dense - base))


def shadow_table():
    stream = io.BytesIO()
    shadow_strip(32, response).save(stream, format="PNG")
    return stream.getvalue()


def skin_plan(root, read, changes, *, full=False):
    """Share the per-light ramp and shadow table without sharing albedo or culling."""
    for asset in (FACE_RAMP, FACE_LUT):
        image = material_path(root, asset).with_suffix(".png")
        meta = read(Path(str(image) + ".azmeta"))
        if not read(image) or not meta or json.loads(meta)["id"] != asset:
            raise ValueError(f"Missing skin texture: {asset}")
    for identity in (FACE, BODY):
        path = material_path(root, identity)
        meta = Path(str(path) + ".azmeta")
        source, original = read(path), read(meta)
        if not source or not original:
            raise ValueError(f"Missing skin material or metadata: {path}")
        doc, record = json.loads(source), json.loads(original)
        surface, = doc["surface"]["materials"]
        profile = surface["extras"]["azureRenderMaterial"]
        face = identity == FACE
        if (record["id"] != identity or profile["shadowColorLut"].get("flipV", False)
                or profile["nprDiffuse"]["lightingInputs"] != "host-scene-radiance"):
            raise ValueError("Unexpected skin material binding")
        deps = record["dependencies"]
        for field, usage, expected, target in (
            ("diffuseRamp", "linear", FACE_RAMP if face else BODY_RAMP, FACE_RAMP),
            ("shadowColorLut", "albedo", str(VARIANT) if face else BODY_LUT, FACE_LUT),
        ):
            slot = doc["textures"][str(profile[field]["texture"])]
            old = slot["asset"]
            if slot["usage"] != usage or deps.count(old) != 1 or (old != target and target in deps):
                raise ValueError(f"Invalid skin dependency: {field}")
            update(slot, "asset", expected, target)
            deps[deps.index(old)] = target
        base = PALETTE[FACE]["base"][1] if face else [.95, .79, .88, 1]
        material = surface["pbrMetallicRoughness"]
        update(material, "baseColorFactor", base, [1, .84, .80, 1] if full else [1, .887, .89, 1])
        if full:
            update(material, "roughnessFactor", .5 if face else .82, .82)
        adjustment = profile["colorAdjustment"]
        update(adjustment, "brightness", 1.07 if face else .96, 1.03 if full else 1.)
        update(adjustment, "tint", PALETTE[FACE]["tint"][1] if face else [.24, .12, .19, .04],
               [.33, .23, .21, .055])
        rim = dict(color=[.46, .36, .35], intensity=.045, width=.76)
        update(adjustment, "rim", rim if face else dict(rim, color=[.46, .36, .34], width=.74), rim)
        bands = profile["nprDiffuse"].pop("sceneBands", None)
        if bands is not None and (not face or bands != dict(
                additionalWeight=.81, maximum=.8, minimum=0., schemaVersion=1, unlitMix=.067)):
            raise ValueError("Conflicting skin light bands")
        for target, before, value in ((path, source, doc), (meta, original, record)):
            if json.loads(before) != value:
                changes[target] = before, encode(value)


def dress_plan(root, read, changes):
    """Keep local light direction on cloth and reduce grazing highlights."""
    for identity in (HAIR, OUTFIT):
        path = material_path(root, identity)
        source = read(path)
        if not source:
            raise ValueError(f"Missing full-body material: {path}")
        doc = json.loads(source)
        surface, = doc["surface"]["materials"]
        profile = surface["extras"]["azureRenderMaterial"]
        light = profile["nprDiffuse"]
        if light["lightingInputs"] != "host-scene-radiance" or "sceneBands" in light:
            raise ValueError(f"Unexpected per-light input: {path}")
        adjustment = profile["colorAdjustment"]
        if identity == HAIR:
            rim = PALETTE[HAIR]["rim"][1]
            update(adjustment, "rim", rim, dict(rim, width=.34, intensity=.23))
            update(adjustment, "brightness", PALETTE[HAIR]["brightness"][1], 1.03)
        else:
            update(surface["pbrMetallicRoughness"], "baseColorFactor",
                   [.86, .68, .82, 1], [.90, .76, .82, 1])
            update(adjustment, "brightness", .89, .98)
            update(adjustment, "saturation", 1.14, 1.07)
            update(adjustment["rim"], "width", .78, .53)
            update(adjustment["rim"], "intensity", .06, .035)
        if doc != json.loads(source):
            changes[path] = source, encode(doc)


def plan(assets, parts=("skin", "hair")):
    """Apply after room_night_finish. Keep the original table for other material users."""
    root = assets.resolve(strict=True)
    changes = {}

    def read(path):
        if path.is_symlink() or not path.resolve().is_relative_to(root):
            raise ValueError(f"Unowned input: {path}")
        return path.read_bytes() if path.exists() else None

    def create(path, data):
        current = read(path)
        if current is None:
            changes[path] = None, data
        elif current != data:
            raise ValueError(f"Conflicting table: {path}")

    if "full-body" in parts:
        if set(parts) != {"full-body"}:
            raise ValueError("Choose full-body lighting or individual material adjustments")
        skin_plan(root, read, changes, full=True)
        dress_plan(root, read, changes)
        return changes
    if "skin" in parts:
        if "face" in parts:
            raise ValueError("Choose shared skin or the face-only diagnostic")
        skin_plan(root, read, changes)
    for part in dict.fromkeys(parts):
        if part == "skin":
            continue
        if part not in ("face", "hair"):
            raise ValueError(f"Unknown portrait material: {part}")
        identity = FACE if part == "face" else HAIR
        path = material_path(root, identity)
        source = read(path)
        if source is None:
            raise FileNotFoundError(path)
        doc = json.loads(source)
        surface, = doc["surface"]["materials"]
        profile = surface["extras"]["azureRenderMaterial"]
        if part == "hair":
            base = PALETTE[HAIR]["rim"][1]
            update(profile["colorAdjustment"], "rim", base, dict(base, width=.34))
        else:
            if (surface["pbrMetallicRoughness"]["baseColorFactor"] != PALETTE[FACE]["base"][1]
                    or profile["colorAdjustment"]["brightness"] != PALETTE[FACE]["brightness"][1]
                    or profile["shadowColorLut"].get("flipV", False)):
                raise ValueError("Expected the night face palette and RGB strip orientation")
            index = profile["shadowColorLut"]["texture"]
            slot = doc["textures"][str(index)]
            meta = Path(str(path) + ".azmeta")
            original = read(meta)
            if original is None:
                raise FileNotFoundError(meta)
            record = json.loads(original)
            if slot["asset"] != str(VARIANT) and str(VARIANT) in record["dependencies"]:
                raise ValueError("Duplicate portrait shadow dependency")
            if (record["id"] != identity or slot["usage"] != "albedo"
                    or record["dependencies"].count(slot["asset"]) != 1):
                raise ValueError("Unexpected shadow table binding")
            texture = path.with_name(VARIANT.hex + ".png")
            create(texture, shadow_table())
            create(Path(str(texture) + ".azmeta"), encode(dict(
                id=str(VARIANT), dependencies=[], schemaVersion=1, settings=dict(retainSourceSnapshot=False))))
            previous = slot["asset"]
            update(slot, "asset", FACE_LUT, str(VARIANT))
            if previous != slot["asset"]:
                deps = record["dependencies"]
                deps[deps.index(previous)] = slot["asset"]
                changes[meta] = original, encode(record)
        if doc != json.loads(source):
            changes[path] = source, encode(doc)
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--part", choices=("skin", "face", "hair", "full-body"), action="append")
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets, args.part or ("skin", "hair"))
    if args.apply:
        apply(changes)
    print(json.dumps({str(p): dict(before=digest(a), after=digest(b))
                      for p, (a, b) in changes.items()}, indent=2))
