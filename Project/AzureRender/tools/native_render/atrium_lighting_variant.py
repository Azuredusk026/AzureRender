"""Build an additive lighting variant using the mounted project's existing resources."""
import argparse
import copy
import math
import json
from pathlib import Path
import uuid

from native_render.atrium_material_profile import value

PROFILE = Path(__file__).with_name("atrium-neutral.json")


def rgb(channels):
    if not isinstance(channels, list) or len(channels) != 3:
        raise ValueError("Expected three linear color channels")
    return [value({"channel": item}, "channel", 16) for item in channels]


def read(path):
    return json.loads(path.read_bytes())


def add_walkway_lights(level, profile):
    """Mount finite point sources on the world, independent of the follow camera."""
    if profile.get("schemaVersion") != 1 or not isinstance(profile.get("points"), list):
        raise ValueError("Expected a versioned point light list")
    existing = {n["id"] for n in level["nodes"] + level.get("lights", [])}
    nodes, lights = [], []
    for item in profile["points"]:
        name = item["id"]
        if not isinstance(name, str) or not name.strip() or name in existing:
            raise ValueError("Conflicting light identity")
        position = item["position"]
        if not isinstance(position, list) or len(position) != 3 or any(
                type(c) not in (float, int) or not math.isfinite(c) for c in position):
            raise ValueError("Expected a finite world position")
        radius = value(item, "radius", 128)
        if radius == 0:
            raise ValueError("Expected a positive radius")
        existing.add(name)
        transform = dict(type="azure.transform", version=1, data=dict(translation=position[:]))
        nodes.append(dict(id=name, name=name, components={"azure.transform": transform}))
        receivers = dict(schemaVersion=1, surfaces=True, characters=True)
        shape = dict(type="point", falloff="smooth-inverse-square",
                     specularScale=value(item, "specularScale", 1), receivers=receivers)
        lights.append(dict(id=name, color=rgb(item["color"]), intensity=value(item, "intensity", 256),
                           radius=radius, nodeId=name, enabled=True, shape=shape))
    level["nodes"].extend(nodes)
    level.setdefault("lights", []).extend(lights)


def add_directional_fill(level, source, fields):
    """Reuse the source receiver mask. Keep the new light independent of entity movement."""
    direction = fields["direction"]
    if (not isinstance(direction, list) or len(direction) != 3
            or any(type(c) not in (int, float) or not math.isfinite(c) for c in direction)
            or not math.isclose(math.hypot(*direction), 1, abs_tol=1e-4)):
        raise ValueError("Expected a normalized directional vector")
    identifier = fields["id"]
    if not identifier or any(item.get("id") == identifier for item in level["lights"] + level["nodes"]):
        raise ValueError("Expected a new light identifier")
    owner, = [item for item in level["nodes"] if item["id"] == source["nodeId"]]
    if owner.get("parentId") or source["shape"]["type"] != "directional":
        raise ValueError("Expected a world-space directional light")
    node = {"id": identifier, "name": identifier, "parentId": "", "resourceId": "",
            "components": {"azure.transform": copy.deepcopy(owner["components"]["azure.transform"])}}
    light = copy.deepcopy(source)
    light.update(id=identifier, nodeId=identifier, color=rgb(fields["color"]),
                 intensity=value(fields, "intensity", 16))
    light["shape"].update(direction=direction[:], specularScale=value(fields, "specularScale", 1))
    level["nodes"].append(node)
    level["lights"].append(light)


def variant(project, profile):
    if profile["schemaVersion"] != 1:
        raise ValueError("Unsupported lighting variant")
    desc = read(project / "playable.azureproject")
    if any(item["name"] == "neutral" for item in desc["mounts"]):
        raise ValueError("Lighting mount already exists")
    # Keep the scene URI stable for restart actions and hot reload.
    stage, = [item for item in desc["mounts"] if item["name"] == "stage"]
    if desc["startupScene"] != "stage:/playable.azurelevel" or stage["path"] != "scene":
        raise ValueError("Unexpected scene mount")
    stage["path"] = "neutral"
    level = read(project / "scene/playable.azurelevel")
    bloom = profile["bloom"]
    level["renderSettings"].update(bloomThreshold=value(bloom, "threshold", 16),
                                   bloomStrength=value(bloom, "strength", 1))
    fill = profile["fill"]
    light, = [item for item in level["lights"] if item["id"] == fill["id"]]
    mask = light["shape"]["receivers"]
    if mask["surfaces"] or not mask["characters"]:
        raise ValueError("Expected character-only fill")
    light.update(color=rgb(fill["color"]), intensity=value(fill, "intensity", 16))
    if "rearFill" in profile:
        add_directional_fill(level, light, profile["rearFill"])
    files = {"neutral.azureproject": desc, "neutral/playable.azurelevel": level}
    for filename in profile["materials"]:
        if Path(filename).name != filename or not filename.endswith(".azurematerial"):
            raise ValueError("Expected a material filename")
        source = project / "assets/linear-display-materials" / filename
        document = read(source)
        meta = read(source.with_name(filename + ".azmeta"))
        material, = document["surface"]["materials"]
        settings = material["extras"]["azureRenderMaterial"]
        if settings["class"] != "fabric":
            raise ValueError("Expected a fabric surface")
        settings["nprDiffuse"]["lighting"]["ambientColor"] = rgb(profile["ambientColor"])
        slots, = [node["materialSlots"] for node in level["nodes"]
                  if meta["id"] in node.get("materialSlots", {}).values()]
        key = "name:" + material["name"]
        if slots[key] != meta["id"]:
            raise ValueError("Unexpected material binding")
        slots[key] = meta["id"] = str(uuid.uuid5(uuid.UUID(meta["id"]), "neutral"))
        files["neutral/" + filename] = document
        files["neutral/" + filename + ".azmeta"] = meta
    return files


def install(project):
    files = variant(project, read(PROFILE))
    if (project / "neutral.azureproject").exists():
        raise FileExistsError("Lighting project already installed")
    (project / "neutral").mkdir()
    for name in sorted(files, key=lambda key: key == "neutral.azureproject"):
        with (project / name).open("x", encoding="utf-8") as stream:
            json.dump(files[name], stream, ensure_ascii=False, indent=2)
            stream.write("\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("project", type=Path)
    install(parser.parse_args().project)
