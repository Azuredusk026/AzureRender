"""Apply the night portrait and desk palette to a staged contact-lighting package."""

import argparse
import json
from pathlib import Path

from tools.npr_room.room_night import PAPER_LIGHT, digest
from tools.npr_room.room_relight import DESK, FACE, HAIR, apply, encode, material_path, update


# Values are linear material inputs. Each pair specifies the expected and target value.
PALETTE = {
    FACE: {
        "base": ([1, .84, .85, 1], [1, 1, .93, 1]),
        "brightness": (.89, 1.07),
        "tint": ([.3, .14, .18, .04], [.22, .28, .35, .06]),
    },
    HAIR: {
        "brightness": (.78, .9),
        "tint": ([.017, .043, .09, .075], [.021, .056, .113, .10]),
        "rim": ({"color": [.22, .44, .73], "intensity": .14, "width": .79},
                {"color": [.10, .56, 1], "intensity": .43, "width": .58}),
    },
    DESK: {
        "base": ([.42, .335, .245, 1], [.48, .39, .35, 1]),
    },
}


def tune_material(document, fields):
    material, = document["surface"]["materials"]
    adjustment = material["extras"]["azureRenderMaterial"]["colorAdjustment"]
    for key, pair in fields.items():
        if key == "base":
            update(material["pbrMetallicRoughness"], "baseColorFactor", *pair)
        else:
            update(adjustment, key, *pair)


def tune_light(level):
    lamp, = [light for light in level["lights"] if light["id"] == PAPER_LIGHT]
    update(lamp, "color", [1, .67, .085], [1, .61, .072])


def plan(assets):
    root = assets.resolve(strict=True)
    changes = {}
    for identity in (*PALETTE, None):
        path = material_path(root, identity) if identity else root / "room.azurelevel"
        if path.is_symlink() or not path.resolve().is_relative_to(root):
            raise ValueError(f"Unowned input: {path}")
        before = path.read_bytes()
        document = json.loads(before)
        if identity:
            tune_material(document, PALETTE[identity])
        else:
            tune_light(document)
        if document != json.loads(before):
            changes[path] = before, encode(document)
    return changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", type=Path, required=True)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    changes = plan(args.assets)
    if args.apply:
        apply(changes)
    print(json.dumps({str(p): dict(before=digest(a), after=digest(b))
                      for p, (a, b) in changes.items()}, indent=2))


if __name__ == "__main__":
    main()
