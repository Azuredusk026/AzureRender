"""Compare a registered still with captured runtime slots and the shipping project."""

import argparse
from copy import deepcopy
import hashlib
import json
from pathlib import Path
import uuid


MESHES = {
    "Face": "heroine-face", "Body": "heroine-body", "Hair1": "heroine-hair",
    "Paka1": "heroine-jacket", "Top1": "heroine-top",
    "m_plant": "exchange-node-17948423897004878-255",
    "m_bookshelf": "exchange-node-17948423897004894-257",
}
SLOT = "name:unity-slot-0"


def unique(rows, key, value):
    matches = [row for row in rows if row[key] == value]
    if len(matches) != 1:
        raise ValueError(f"Expected one {key}={value}, found {len(matches)}")
    return matches[0]


def enabled_lights(level):
    """Require an unambiguous still. Live phase scripts may switch controls later."""
    active = {}
    seen = set()
    for light in level["lights"]:
        key = light["id"]
        if key in seen:
            raise ValueError(f"Duplicate light: {key}")
        seen.add(key)
        node = unique(level["nodes"], "id", light["nodeId"])
        control = node["components"].get("azure.light-control")
        if type(light["enabled"]) is not bool or (
                control is not None and control["data"]["enabled"] is not light["enabled"]):
            raise ValueError(f"Inconsistent light control: {key}")
        if light["enabled"]:
            active[key] = light
    return active


def omit_light(level, key):
    """Make one counterfactual without changing any other enabled light."""
    before = enabled_lights(level)
    if key not in before:
        raise ValueError(f"Inactive or missing light: {key}")
    clone = deepcopy(level)
    light = unique(clone["lights"], "id", key)
    light["enabled"] = False
    node = unique(clone["nodes"], "id", light["nodeId"])
    control = node["components"].get("azure.light-control")
    if control is not None:
        control["data"]["enabled"] = False
    del before[key]
    if enabled_lights(clone) != before:
        raise ValueError("Unexpected change to other lights")
    return clone


def material(assets, identifier):
    name = uuid.UUID(identifier).hex + ".azurematerial"
    matches = [path for path in assets.rglob(name) if path.is_file()]
    if len(matches) != 1:
        raise ValueError(f"Ambiguous or missing material: {identifier}")
    path, = matches
    if json.loads(Path(str(path)+".azmeta").read_bytes())["id"] != identifier:
        raise ValueError(f"Material identity mismatch: {identifier}")
    return path


def audit(reference, production, still, meshes=MESHES):
    """Record raw values. Equal intensities do not imply equal radiance."""
    frame = json.loads(reference.read_bytes())
    scene = json.loads(production.read_bytes())
    level = json.loads(still.read_bytes())
    active = enabled_lights(level)
    lights, surfaces = {}, {}
    for key, light in active.items():
        original = unique(scene["lights"], "id", key)
        if dict(original, enabled=True) != light:
            raise ValueError(f"Registered light drift: {key}")
        for doc in (scene, level):
            node = unique(doc["nodes"], "id", light["nodeId"])
            transform = node["components"]["azure.transform"]["data"]
            if doc is scene:
                baseline = transform
            elif transform != baseline:
                raise ValueError(f"Registered transform drift: {key}")
        lights[key] = dict(runtime=light, transform=transform, source=None)
    for captured in frame["lights"]:
        if captured["enabled"]:
            key = f"room-phase-{frame['weather'].lower()}-unity-light-{captured['id']}"
            if key not in lights or lights[key]["source"] is not None:
                raise ValueError(f"Missing or ambiguous captured light: {key}")
            lights[key]["source"] = captured
    for mesh, node_id in meshes.items():
        renderer = unique(frame["renderers"], "mesh", mesh)
        source = unique(renderer["materials"], "slot", 0)
        slot = unique(scene["nodes"], "id", node_id)["materialSlots"][SLOT]
        if unique(level["nodes"], "id", node_id)["materialSlots"][SLOT] != slot:
            raise ValueError(f"Registered slot drift: {node_id}")
        a, b = (material(path.parent, slot).read_bytes() for path in (production, still))
        if a != b:
            raise ValueError(f"Registered material drift: {node_id}")
        target, = json.loads(a)["surface"]["materials"]
        surfaces[mesh] = dict(node=node_id, slot=slot, sha256=hashlib.sha256(a).hexdigest(),
                              source=source, runtime=target["extras"]["azureRenderMaterial"])
    return dict(frame=frame["frame"], time=frame["simulationTime"], environment=frame["environment"],
                lights=lights, surfaces=surfaces, camera=frame["position"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("reference", "production", "still"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    print(json.dumps(audit(args.reference, args.production, args.still), indent=2))
