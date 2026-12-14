"""Stage a lighting profile in a fresh task directory for flat project mounts."""
import argparse
import json
import math
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[2]
PUBLIC = ROOT / "projects/Core3CShowcase"
PROFILE = Path(__file__).with_name("atrium_workshop.json")


def apply_lighting(level, profile):
    if profile["schemaVersion"] != 1 or level["sceneType"] != "character":
        raise ValueError("Expected lighting profile 1 and a character level")
    if level.get("lights") or set(level.get("renderSettings", {})) - {"platform"}:
        raise ValueError("The project already specifies lighting or presentation")
    names = {node["id"] for node in level["nodes"]}
    nodes = list(level["nodes"])
    for light in profile["lights"]:
        name = light["nodeId"]
        if not name or name in names or light["id"] != name:
            raise ValueError("Conflicting light identity")
        direction = light["shape"]["direction"]
        if len(direction) != 3 or not math.isclose(math.hypot(*direction), 1, abs_tol=1e-5):
            raise ValueError("Expected a normalized direction")
        names.add(name)
        transform = dict(type="azure.transform", version=1, data=dict(translation=[0, 0, 0]))
        nodes.append(dict(id=name, components={"azure.transform": transform}))
    presentation = profile["renderSettings"]
    if set(presentation) - {"schemaVersion", "sceneLighting", "stylized", "silhouetteOutline",
                            "innerOutline", "shadowDistance", "skyIntensity", "bloomStrength",
                            "bloomThreshold", "antiAliasing", "lensDispersion", "screenSpaceReflection"}:
        raise ValueError("Profile includes a non-portable rendering option")
    settings = {**level.get("renderSettings", {}), **presentation}
    return dict(level, nodes=nodes, renderSettings=settings, lights=profile["lights"])


def apply_finish(gltf, finish):
    if len(gltf["materials"]) != 1:
        raise ValueError("Material selection requires a single material")
    material = gltf["materials"][0]
    pbr = dict(material["pbrMetallicRoughness"])
    updated = dict(material, pbrMetallicRoughness=pbr)
    for key, value in finish.items():
        size = {"baseColorFactor": 4, "emissiveFactor": 3,
                "roughnessFactor": 1, "metallicFactor": 1}.get(key)
        parts = [value] if size == 1 else value
        if not size or not isinstance(parts, list) or len(parts) != size or any(
                type(v) not in (float, int) or not 0 <= v <= 1 for v in parts):
            raise ValueError(f"Invalid glTF factor: {key}")
        target = updated if key == "emissiveFactor" else pbr
        target[key] = value
    return dict(gltf, materials=[updated])


def stage(run, source, profile):
    run = run.resolve(strict=True)
    if (run.parent != (ROOT / "build/runs").resolve() or not (run / "budget.json").is_file()
            or (run / ".finished").exists()):
        raise ValueError("Expected an active managed run")
    output = run / "daylight"
    files = set()
    changes = {}
    assets = source / "assets"
    for doc in (source / "project.azureproject", source / "apprentice.azureproject"):
        project = json.loads(doc.read_bytes())
        if project["mounts"] != [{"name": "assets", "path": "assets"}]:
            raise ValueError("Only flat assets mounts are supported")

        reference = project["startupScene"]
        level = assets / next(asset_names(reference), "")
        if level.suffix != ".azurelevel" or level.resolve().parent != assets.resolve():
            raise ValueError("Expected an immediate child of the assets mount")
        data = json.loads(level.read_bytes())
        changes[level] = apply_lighting(data, profile)
        files.add(doc)
        files.add(level)
        for node in data["nodes"] + data["resources"]:
            for name in asset_names(node):
                path = assets / name
                if not name or path.resolve(strict=True).parent != assets.resolve():
                    raise ValueError("Unsupported asset reference")
                files.add(path)
    for name, finish in profile["materials"].items():
        path = assets / name
        if path not in files or path.suffix != ".gltf" or path.name != name:
            raise ValueError(f"Unbound material: {name}")
        changes[path] = apply_finish(json.loads(path.read_bytes()), finish)
    files.update([Path(str(f) + ".azmeta") for f in files if f.parent == assets])
    if not all(f.is_file() and not f.is_symlink() for f in files):
        raise ValueError("Missing file or symbolic link in project")
    output.mkdir()
    (output / "assets").mkdir()
    for f in files:
        dest = output / f.relative_to(assets.parent)
        if f in changes:
            dest.write_text(json.dumps(changes[f], indent=2, allow_nan=False) + "\n", encoding="utf8")
        elif f.suffix in (".glb", ".gltf"):
            dest.hardlink_to(f)
        else:
            shutil.copyfile(f, dest)
    return output


def asset_names(value):
    if isinstance(value, dict):
        for item in value.values():
            yield from asset_names(item)
    elif isinstance(value, list):
        for item in value:
            yield from asset_names(item)
    elif isinstance(value, str) and value.startswith("assets:/"):
        name = value.removeprefix("assets:/")
        if Path(name).name != name or ":" in name or name in (".", ".."):
            raise ValueError("Expected a single asset filename")
        yield name


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    task = parser.parse_args()
    print(stage(task.run, PUBLIC,
                json.loads(PROFILE.read_bytes())))
