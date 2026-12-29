"""Convert the verified night hair material to the engine's strand response."""
import argparse
import json
from pathlib import Path

from tools.npr_room.room_night import digest
from tools.npr_room.room_relight import HAIR, apply, encode, material_path


def strand_material(data, recipe):
    if recipe["schemaVersion"] != 1:
        raise ValueError("Unsupported strand recipe")
    if digest(data) == recipe["after"]:
        return data
    if digest(data) != recipe["before"]:
        raise ValueError("Unrecognized input hair material")
    doc = json.loads(data)
    material, = doc["surface"]["materials"]
    profile = material["extras"]["azureRenderMaterial"]
    if (profile["class"] != "generic" or profile["schemaVersion"] != 2
            or profile["features"] != ["diffuse-ramp"] or profile["styleParameters"][2] != 0
            or profile["specularInput"]["source"] != "emissive-alpha"
            or profile["nprDiffuse"]["lightingInputs"] != "host-scene-radiance"):
        raise ValueError("Conflicting strand owner")
    for key in ("nprDiffuse", "specularInput", "colorAdjustment"):
        del profile[key]
    profile.update({"class": "hair", "features": ["diffuse-ramp", "hair-anisotropy"],
                    "hair": recipe["hair"], "featureParameters": [1, 1, 1, 1],
                    "styleParameters": [1, 1, 0, recipe["rim"]],
                    "radianceScale": recipe["radianceScale"]})
    material["pbrMetallicRoughness"]["baseColorFactor"] = recipe["baseColorFactor"]
    output = encode(doc)
    if digest(output) != recipe["after"]:
        raise ValueError("Strand recipe fingerprint mismatch")
    return output


def plan(assets):
    root = assets.resolve(strict=True)
    path = material_path(root, HAIR)
    if path.resolve(strict=True) != path:
        raise ValueError("Unexpected linked path")
    recipe = json.loads(Path(__file__).with_name("room-strands.json").read_bytes())
    current = path.read_bytes()
    updated = strand_material(current, recipe)
    return {} if current == updated else {path: (current, updated)}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets)
    if args.apply:
        apply(changes)
    print([str(path) for path in changes])
