"""Stage measured angular skin bands and directional hair on a verified Room copy."""

import argparse
import json
from pathlib import Path

from tools.npr_room.local_irradiance import local_grid
from tools.npr_room.room_night import digest
from tools.npr_room.room_night_style import surface, verify_inputs
from tools.npr_room.room_relight import BODY, FACE, HAIR, apply, encode, material_path
from tools.npr_room.toon_response import angular_steps


SKIN = "86727e49-0b05-578a-bbd4-dd8b71473ace"


def hair_response(data):
    doc = json.loads(data)
    profile = surface(doc)["extras"]["azureRenderMaterial"]
    bands = dict(schemaVersion=1, minimum=0, maximum=1, unlitMix=0, additionalWeight=1)
    diffuse = profile["nprDiffuse"]
    if (profile["class"] != "generic" or diffuse["lightingInputs"] != "host-scene-radiance"
            or diffuse.get("sceneBands", bands) != bands or profile["styleParameters"][2] != 0):
        raise ValueError("Conflicting hair lighting model")
    diffuse["sceneBands"] = bands
    return encode(doc)


def skin_response():
    return angular_steps([[3, 19, 41], [49, 53, 81], [226, 222, 226]],
                         [(.56, .024), (.72, .055)])


def plan(assets):
    root = assets.resolve(strict=True)
    lock = json.loads(Path(__file__).with_name("room-night-alignment.json").read_bytes())
    if lock["schemaVersion"] != 1:
        raise ValueError("Unsupported alignment recipe")
    files = lock["files"]
    verify_inputs(root, files)
    for identity in (FACE, BODY):
        path = material_path(root, identity)
        doc = json.loads(path.read_bytes())
        if doc["textures"]["1"] != dict(asset=SKIN, usage="linear"):
            raise ValueError("Skin ramp binding changed")
    hair = material_path(root, HAIR)
    ramp = material_path(root, SKIN).with_suffix(".png")
    outputs = {hair: hair_response(hair.read_bytes()), ramp: skin_response()}
    probe = "source-atmosphere/night-reading.aziv"
    source = (root/probe).read_bytes()
    if digest(source) == files[probe]["before"]:
        outputs[root/probe] = local_grid(source, **lock["bounce"])
    changes = {}
    for path, data in outputs.items():
        expected = files[path.relative_to(root).as_posix()]
        if digest(data) != expected["after"]:
            raise ValueError(f"Output fingerprint changed: {path.name}")
        current = path.read_bytes()
        if current != data:
            if digest(current) != expected["before"]:
                raise ValueError(f"Input changed during planning: {path.name}")
            changes[path] = current, data
    return changes


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, type=Path)
    parser.add_argument("--apply", action="store_true", help="Apply only to an isolated candidate")
    args = parser.parse_args()
    changes = plan(args.assets)
    if args.apply:
        apply(changes)
    print(json.dumps({str(p): dict(before=digest(a), after=digest(b))
                      for p, (a, b) in changes.items()}, indent=2))
