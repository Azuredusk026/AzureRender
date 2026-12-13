"""Preview the portrait material adjustments on a staged night package."""

import argparse
import io
import json
from pathlib import Path
import uuid

import numpy as np

from tools.npr_room.room_night import digest
from tools.npr_room.room_night_finish import PALETTE
from tools.npr_room.room_relight import FACE, HAIR, apply, encode, material_path, update
from tools.npr_room.room_source_surfaces import shadow_strip


FACE_LUT = "9e60ffcd-9f7c-5e6d-af24-28907b4d7b80"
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


def plan(assets, parts=("face", "hair")):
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

    for part in dict.fromkeys(parts):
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
    parser.add_argument("--part", choices=("face", "hair"), action="append")
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets, args.part or ("face", "hair"))
    if args.apply:
        apply(changes)
    print(json.dumps({str(p): dict(before=digest(a), after=digest(b))
                      for p, (a, b) in changes.items()}, indent=2))
