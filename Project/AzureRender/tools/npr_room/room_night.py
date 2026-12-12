"""Preview or apply the measured night lighting and prop materials to staged Room assets."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import uuid

from tools.npr_room.room_relight import apply, encode, update


CATALOG = Path(__file__).resolve().parents[2] / "assets_private/npr-room-dev/image-catalog"
NIGHT = "source-atmosphere/night.aziv"
INDOOR = "source-atmosphere/night-reading.aziv"
PROBE_SHA = "f047474c9c0e125c63fcc78b8fe20336c77d98489fc514179f2b823a63209d67"
PAPER_LIGHT = "room-phase-night-unity-light-48930"
BOUNCE = "room-phase-night-desk-bounce"
SCREEN = "room-surfaces/3dd84408f278df6448dcfde195950ce8.azurematerial"
KEYBOARD = "room-visual-surfaces/70b83f34cb035030a9f21b7b17839212.azurematerial"
SHADE = "source-fixtures/10b431a46ffd5541b5a00e612ed8be92.gltf"
SLOT = "44f4e437528f51b44a3b312e883b27c8"
TEXTURE = f"room-surfaces/{SLOT}.png"
TEXTURE_SHA = "0ea66c46828036a9c79698278ff727b0735065edab108c94ad17a42c42a66b1e"
# Only replace complete prop documents whose inputs match the measured session.
SOURCE_SHA = {
    SCREEN: "79b6f349d2fdcf94bec0e656648dc6a8ac326b923608828a1e7f83a5a637ac65",
    SCREEN + ".azmeta": "57be4808ba02f12a0f6e6a79885ceb9c1330305f1d00b78f792efb246b1496ec",
    KEYBOARD: "450428b45f00695103106a9f978ffc70ffc46013695c63ce7418e6af1e2c62aa",
    SHADE: "be6b794c93790c3b6aeb177507a21779e6dcd14ead4bf53c92a8aea9bd3a1b40",
}


def digest(data):
    return hashlib.sha256(data).hexdigest() if data is not None else None


def indoor_probe(source):
    """Change only the constant and world-Z coefficients of each AZIV0002 RGB cell."""
    if digest(source) != PROBE_SHA:
        raise ValueError("Unexpected night irradiance probe")
    output = bytearray(source)
    for offset in range(36, len(source), 128):
        for channel, (z, base) in enumerate(((-.028, .138), (-.043, .213), (-.058, .299))):
            struct.pack_into("<2f", output, offset + 32 * channel + 8, z, base)
    return bytes(output)


def schedule(script):
    """Bind the point light to the existing night switch without rewriting other Lua."""
    groups = list(re.finditer(rb'(?m)^local authoredLightGroups = \{[^\r\n]*\}', script))
    if len(groups) != 1:
        raise ValueError("Expected one authored light table")
    table = groups[0].group()
    night, = re.finditer(rb'\["Night"\]=\{([^{}]*)\}', table)
    anchor = f'"{PAPER_LIGHT}"'.encode()
    extra = f'"{BOUNCE}"'.encode()
    ids = [item.strip() for item in night.group(1).split(b",")]
    if (not all(ids) or ids.count(anchor) != 1 or table.count(anchor) != 1
            or script.count(extra) != ids.count(extra) or ids.count(extra) > 1):
        raise ValueError("Conflicting night light bindings")
    if extra in ids:
        return script
    end = groups[0].start() + night.end(1)
    return script[:end] + b"," + extra + script[end:]


def light_and_grade(scene):
    nodes = {n["id"]: n for n in scene["nodes"]}
    lights = {light["id"]: light for light in scene["lights"]}
    if scene["id"] != "room" or len(nodes) != len(scene["nodes"]) or len(lights) != len(scene["lights"]):
        raise ValueError("Expected a Room level with unique nodes and lights")

    # Keep the forearm light in place. The desk fill follows the paper lamp mount.
    anchor = lights[PAPER_LIGHT]
    position = nodes[anchor["nodeId"]]["components"]["azure.transform"]["data"]["translation"]
    lamp = {
        "id": BOUNCE, "nodeId": BOUNCE, "enabled": False,
        "shape": {"type": "point", "falloff": "smooth-inverse-square", "direction": [0, 0, -1]},
        "color": [1, .91, .028], "intensity": 2.75, "radius": .71,
    }
    fixture = {
        "id": BOUNCE, "name": "Desk diffuse fill",
        "components": {
            "azure.light-control": {"data": {"enabled": False}, "type": "azure.light-control", "version": 1},
            "azure.transform": {
                "data": {"translation": [position[0] - .075, position[1] - .014, position[2] - .047]},
                "type": "azure.transform", "version": 1,
            },
        },
    }
    if BOUNCE in lights or BOUNCE in nodes:
        if lights.get(BOUNCE) != lamp or nodes.get(BOUNCE) != fixture:
            raise ValueError("Conflicting desk fill light")
    else:
        scene["lights"].append(lamp)
        scene["nodes"].append(fixture)

    fill = lights["room-phase-night-unity-light-48876"]
    update(fill, "color", [.49, .66, 1], [.56, .8, 1])
    update(fill, "intensity", .58, .61)
    volume = nodes["room-post-process-night"]["components"]["azure.post-process"]["data"]
    update(volume, "tint", [.94, 1., 1.1], [.99, .982, .982])
    update(volume, "gamma", [1., 1.035, 1.065], [1., 1.012, 1.033])
    update(volume, "lift", [.005, .009, .017], [.004, .006, .013])
    variant, = [row for row in scene["irradianceVolume"]["variants"]
                if row["activationNode"] == "source-weather-night"]
    update(variant, "asset", "assets:/" + NIGHT, "assets:/" + INDOOR)


def monitor_assets(catalog):
    slot = json.loads((catalog / "image-catalog.json").read_bytes())["slots"][SLOT]
    media = (catalog / "media" / (TEXTURE_SHA + ".png")).read_bytes()
    if slot["sha256"] != TEXTURE_SHA or digest(media) != TEXTURE_SHA:
        raise ValueError("Unexpected monitor emission map")
    identity = str(uuid.UUID(SLOT))
    material = {
        "name": "unity-slot-0",
        "pbrMetallicRoughness": {
            "baseColorFactor": [.5169811, .5169811, .5169811, 1], "roughnessFactor": 1, "metallicFactor": 0,
        },
        "emissiveTexture": {"index": 0}, "emissiveFactor": [1, .91, .72],
        "extensions": {"KHR_materials_emissive_strength": {"emissiveStrength": 3.4}},
    }
    profile = {
        "parameters": {}, "schemaVersion": 3, "typeId": "azure.profile",
        "surface": {"asset": {"version": "2.0"}, "materials": [material], "textures": [{"source": 0}]},
        "textures": {"0": {"asset": identity, "usage": "emissive"}},
    }
    return {
        TEXTURE: media,
        TEXTURE + ".azmeta": encode({"id": identity, "dependencies": [], "schemaVersion": 1,
                                     "settings": {"retainSourceSnapshot": False}}),
        SCREEN: encode(profile),
        SCREEN + ".azmeta": encode({"id": str(uuid.UUID(Path(SCREEN).stem)), "dependencies": [identity],
                                    "schemaVersion": 1, "settings": {}}),
    }


def prop_assets(keyboard, shade):
    key, = keyboard["surface"]["materials"]
    update(key["pbrMetallicRoughness"], "baseColorFactor", [.36, .36, .4, 1], [.31, .178, .295, 1])
    diffuse = key["extras"]["azureRenderMaterial"]["nprDiffuse"]
    # Use the existing per-light cosine response for the key cap normals.
    bands = diffuse.pop("sceneBands", None)
    if bands is not None and bands != {"additionalWeight": 1., "maximum": .85, "minimum": 0.,
                                       "schemaVersion": 1, "unlitMix": 0.}:
        raise ValueError("Conflicting keyboard diffuse bands")
    light, = [material for material in shade["materials"] if material["name"] == "mt_desk_lamp"]
    update(light["extensions"]["KHR_materials_emissive_strength"], "emissiveStrength", 1.49803925, 3.6)
    return {KEYBOARD: encode(keyboard), SHADE: encode(shade)}


def plan(assets, catalog=CATALOG):
    """Check every input before writing. Keep unrelated changes in the level and Lua."""
    assets = assets.resolve(strict=True)
    inputs = {}

    def read(name):
        path = assets / name
        if path.is_symlink() or not path.resolve().is_relative_to(assets):
            raise ValueError(f"Unexpected staged asset path: {path}")
        if name not in inputs:
            inputs[name] = path.read_bytes() if path.exists() else None
        return inputs[name]

    scene = json.loads(read("room.azurelevel"))
    light_and_grade(scene)
    outputs = {
        "window-time.lua": schedule(read("window-time.lua")),
        INDOOR: indoor_probe(read(NIGHT)),
        INDOOR + ".azmeta": encode({"id": str(uuid.uuid5(uuid.NAMESPACE_URL, "azure:room:night-reading")),
                                    "dependencies": [], "settings": {}, "schemaVersion": 1}),
    }
    if scene != json.loads(read("room.azurelevel")):
        outputs["room.azurelevel"] = encode(scene)
    outputs.update(monitor_assets(catalog))
    outputs.update(prop_assets(json.loads(read(KEYBOARD)), json.loads(read(SHADE))))

    changes = {}
    for name, after in outputs.items():
        before = read(name)
        if before == after:
            continue
        if name not in ("room.azurelevel", "window-time.lua") and digest(before) != SOURCE_SHA.get(name):
            raise ValueError(f"Conflicting night asset: {name}")
        changes[assets / name] = (before, after)
    return changes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, type=Path)
    parser.add_argument("--catalog", type=Path, default=CATALOG)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    assets = args.assets.resolve(strict=True)
    changes = plan(assets, args.catalog)
    if args.apply:
        apply(changes)
    print(json.dumps({p.relative_to(assets).as_posix(): {"before": digest(before), "after": digest(after)}
                      for p, (before, after) in changes.items()}, indent=2))


if __name__ == "__main__":
    main()
