"""Merge the measured Room lighting changes into a staged assets directory."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import struct
import tempfile
import uuid


PROPS = "2454e39e-ad9d-5257-be92-ee7eee7105fc"
PAPER = str(uuid.uuid5(uuid.NAMESPACE_URL, "azure:room:desktop-paper:warm"))
PAPER_NODE = "exchange-node-17948423897009103-392"
HAIR = "c287ba93-1e42-5dea-baee-626f09b37b25"
OUTFIT = "7789b1df-de4a-5836-ac4f-50ef90144a9e"
BODY = "cd6aab9e-eeb5-50c1-ad95-ed05567642c4"
FACE = "ca56a3c0-6f00-5352-ab46-4404c45a6c11"
DESK = "b22e5171-627d-5f4b-ad3b-3aeb3322e520"
CHAIR = "6fc4e882-0911-5c3f-a5ac-a81aa04e780d"
SHADE = "source-fixture-301dc59484ab5f44a340116f9b01486d"
STAND = "exchange-node-17948423897004973-268"
SLOT = "name:unity-slot-0"
CLOUDY_SOURCE = "source-atmosphere/cloudy.aziv"
CLOUDY_ROOM = "source-atmosphere/cloudy-indoor.aziv"
CLOUDY_SHA256 = "a3363c51602ff5f546efe9449fad965c6303fc6948a578f39e21931ad60dee92"
GRADES = {
    "day": {
        "contrast": (1.08, 1.0), "lift": ([0, 0, 0], [.012, .015, .047]),
        "tint": ([1.04, 1, .94], [.94, .94, 1.07]), "saturation": (1.16, .99),
    },
    "sunset": {
        "contrast": (1.06, 1.0), "lift": ([.006, -.008, -.014], [.033, .028, .045]),
        "gamma": ([1.02, .86, .78], [1.02, .97, .94]), "saturation": (1.1, 1.0),
    },
}


def material_path(assets, identity):
    return assets / "room-visual-surfaces" / (uuid.UUID(identity).hex + ".azurematerial")


def update(target, key, source, result):
    if target[key] not in (source, result):
        raise ValueError(f"Conflicting Room lighting field {key}: {target[key]!r}")
    target[key] = result


def encode(document):
    return (json.dumps(document, ensure_ascii=False, separators=(",", ":")) + "\n").encode()


def fixture_schedule(script):
    """Keep window selection, saves and the remaining fixture gates byte-identical."""
    for node, source, target in (
        (SHADE, '"Night","Cloudy"', '"Day","Sunset","Night","Cloudy"'),
        (STAND, '"Day","Sunset"', ''),
    ):
        prefix = f'["{node}"]={{'.encode()
        old = prefix + source.encode() + b"}"
        new = prefix + target.encode() + b"}"
        if script.count(prefix) != 1 or (old not in script and new not in script):
            raise ValueError(f"Conflicting Room fixture schedule: {node}")
        script = script.replace(old, new)
    return script


def indoor_probe(source):
    """Mix the captured quadratic sky with a diffuse indoor fill."""
    if hashlib.sha256(source).hexdigest() != CLOUDY_SHA256:
        raise ValueError("Unexpected cloudy ambient probe")
    # AZIV0002 stores eight 128-byte cells after a 36-byte header.
    result = bytearray(source)
    for offset in range(36, len(source), 128):
        values = list(struct.unpack_from("<27f", source, offset))
        for index in range(27):
            values[index] *= .12
        for index, bounce in zip((3, 11, 19), (.22, .21, .14)):
            values[index] += bounce
        struct.pack_into("<27f", result, offset, *values)
    return bytes(result)


def plan(assets):
    """Return checked before/after bytes, leaving unrelated level fields intact."""
    files = {}

    def contents(path):
        if not path.resolve().is_relative_to(assets.resolve()) or path.is_symlink():
            raise ValueError(f"Invalid asset path: {path}")
        if path not in files:
            files[path] = path.read_bytes() if path.exists() else None
        return files[path]

    def read(path):
        raw = contents(path)
        return json.loads(raw) if raw is not None else None

    def surface(identity, name):
        path = material_path(assets, identity)
        doc = read(path)
        meta = read(Path(str(path) + ".azmeta"))
        material, = doc["surface"]["materials"]
        if meta["id"] != identity or material["name"] != name:
            raise ValueError(f"Unexpected Room surface: {path}")
        return path, doc, meta, material

    level = assets / "room.azurelevel"
    scene = read(level)
    nodes = {node["id"]: node for node in scene["nodes"]}
    if scene["id"] != "room" or len(nodes) != len(scene["nodes"]):
        raise ValueError("Expected a Room level with unique nodes")
    outputs = {}
    for phase, fields in GRADES.items():
        volume = nodes["room-post-process-" + phase]["components"]["azure.post-process"]["data"]
        for key, values in fields.items():
            update(volume, key, *values)

    if nodes[SHADE]["parentId"] != nodes[STAND]["parentId"]:
        raise ValueError("Expected the shared lamp mount")
    script = assets / "window-time.lua"
    schedule = fixture_schedule(contents(script))
    if schedule != files[script]:
        outputs[script] = schedule

    cloudy, = [entry for entry in scene["irradianceVolume"]["variants"]
               if entry["activationNode"] == "source-weather-cloudy"]
    update(cloudy, "asset", "assets:/" + CLOUDY_SOURCE, "assets:/" + CLOUDY_ROOM)
    probe = indoor_probe(contents(assets / CLOUDY_SOURCE))
    meta = {"dependencies": [], "id": str(uuid.uuid5(uuid.NAMESPACE_URL, "azure:room:cloudy-indoor")),
            "schemaVersion": 1, "settings": {}}
    for path, payload in ((assets / CLOUDY_ROOM, probe), (assets / (CLOUDY_ROOM + ".azmeta"), encode(meta))):
        if contents(path) is None:
            outputs[path] = payload
        elif files[path] != payload:
            raise ValueError(f"Conflicting indoor probe: {path}")

    update(scene["renderSettings"], "shadowDistance", 100, 9.0)
    lights = {light["id"]: light for light in scene["lights"]}
    key = lights["room-phase-night-unity-light-48864"]["shape"]
    if key["type"] != "directional":
        raise ValueError("Expected a directional night light")
    # The window admits this axis at the desk, head and sleeve.
    update(key, "direction", [-.15085409266014052, -.9885281635915998, .007423780297469592],
           [-.7071067811865476, -.7071067811865476, 0.])
    update(lights["room-phase-night-unity-light-48930"], "color", [1, .77, .25], [1, .77, .14])

    # The desktop paper shares its source profile with other room props.
    paper = nodes[PAPER_NODE]
    if paper["name"] != "m_papers":
        raise ValueError("Expected the desktop paper node")
    update(paper["materialSlots"], SLOT, PROPS, PAPER)
    _, doc, meta, material = surface(PROPS, "mt_room_props")
    update(material["pbrMetallicRoughness"], "baseColorFactor",
           [.68, .66, .64, 1], [1, .74, .41, 1])
    profile = material["extras"]["azureRenderMaterial"]
    adjustment = profile.setdefault("colorAdjustment", {"schemaVersion": 1})
    adjustment.setdefault("brightness", 1)
    update(adjustment, "brightness", 1, 1.05)
    meta["id"] = PAPER
    target = material_path(assets, PAPER)
    for path, data in ((target, doc), (Path(str(target) + ".azmeta"), meta)):
        previous = read(path)
        if previous is None:
            outputs[path] = encode(data)
        elif previous != data:
            raise ValueError(f"Conflicting paper profile: {path}")

    for identity, name, color in (
        (HAIR, "mt_Hair", None), (CHAIR, "mt_Chair", None),
        (OUTFIT, "mt_Outfit", ([.76, .72, .72, 1], [.76, .6, .72, 1])),
        (BODY, "mt_Body", ([.7, .82, .94, 1], [.76, .61, .76, 1])),
        (FACE, "mt_Face", ([.74, .84, 1, 1], [.85, .79, .94, 1])),
        (DESK, "mt_desk_1", ([.66, .5, .38, 1], [.55, .4, .26, 1])),
    ):
        path, doc, _, material = surface(identity, name)
        profile = material["extras"]["azureRenderMaterial"]
        if color:
            update(material["pbrMetallicRoughness"], "baseColorFactor", *color)
        if identity == CHAIR:
            update(profile["styleParameters"], 2, 0, .28)
        if identity in (HAIR, OUTFIT, BODY):
            # Local lamps use the cosine of the incident angle for these surfaces.
            diffuse = profile["nprDiffuse"]
            if diffuse["lightingInputs"] != "host-scene-radiance":
                raise ValueError(f"Unexpected lighting source: {name}")
            if "sceneBands" in diffuse:
                expected = {"schemaVersion": 1, "minimum": 0,
                            "maximum": {HAIR: .85, OUTFIT: .95, BODY: .8}[identity],
                            "additionalWeight": .86 if identity == HAIR else .85,
                            "unlitMix": .14 if identity == HAIR else .15}
                if diffuse["sceneBands"] != expected:
                    raise ValueError(f"Conflicting scene bands: {name}")
                del diffuse["sceneBands"]
            if identity != HAIR:
                update(material["pbrMetallicRoughness"], "roughnessFactor", .5, .82)
        if identity == HAIR:
            update(profile["colorAdjustment"]["tint"], 3, .36, .24)
            update(profile["colorAdjustment"], "brightness", 1.4, 1.16)
        elif identity == OUTFIT:
            update(profile["colorAdjustment"]["tint"], 3, .13, .08)
        if doc != read(path):
            outputs[path] = encode(doc)

    if scene != read(level):
        outputs[level] = encode(scene)
    return {path: (files[path], data) for path, data in outputs.items()}


def replace(path, data):
    # Replace the directory entry, including for staged hard links.
    temporary = tempfile.NamedTemporaryFile(dir=path.parent, delete=False)
    temp_path = Path(temporary.name)
    try:
        with temporary:
            temporary.write(data)
        os.replace(temp_path, path)
    finally:
        temp_path.unlink(missing_ok=True)


def apply(changes):
    written = []
    try:
        for path, (before, after) in changes.items():
            if (path.read_bytes() if path.exists() else None) != before:
                raise ValueError(f"Concurrent change: {path}")
            replace(path, after)
            written.append(path)
    except Exception:
        for path in reversed(written):
            before, after = changes[path]
            if path.read_bytes() == after:
                if before is None:
                    path.unlink()
                else:
                    replace(path, before)
        raise


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--assets", required=True, type=Path)
    parser.add_argument("--apply", action="store_true")
    args = parser.parse_args()
    assets = args.assets.resolve(strict=True)
    changes = plan(assets)
    if args.apply:
        apply(changes)
    print(json.dumps({
        "schemaVersion": 1, "assets": str(assets), "applied": args.apply,
        "files": {path.relative_to(assets).as_posix(): {
            "before": None if before is None else hashlib.sha256(before).hexdigest(),
            "after": hashlib.sha256(after).hexdigest(),
        } for path, (before, after) in changes.items()},
    }, indent=2))


if __name__ == "__main__":
    main()
