"""Materialize a private atrium project with the gameplay follow camera selected."""
import argparse
import json
import math
from pathlib import Path
import shutil
import tempfile
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from fit_captured_emitter_phase import make_patch, unique


def apply_logistics_phase(scene, patch):
    """Apply the emitter phase only when the verified node and animator still match."""
    if not isinstance(patch, list) or len(patch) != 5 or not isinstance(patch[-1], dict):
        raise ValueError("Expected four emitter checks followed by a startTime addition")
    phase = patch[-1].get("value")
    if type(phase) not in (int, float) or not math.isfinite(phase) or not 0 <= phase <= 600:
        raise ValueError("Expected a finite animator start time between 0 and 600 seconds")
    identity = "moving-logistics-down_b_s04"
    expected = make_patch(scene, {"file": "down_b_s04.glb"}, identity, phase)
    if patch != expected:
        raise ValueError("Logistics phase patch does not match the supplied playable scene")
    _, node = unique(scene["nodes"], "id", identity)
    node["components"]["azure.animator"]["data"]["startTime"] = phase


def apply_rear_corridor_floor(scene):
    """Install the static support for the measured lower band of the rear corridor."""
    nodes = {node["id"]: node for node in scene["nodes"]}
    resources = {resource["id"]: resource["asset"] for resource in scene["resources"]}
    floor_asset = "0df55674-dd19-43cf-815c-427b8189bd5d"
    expected_draws = {
        "exchange-node-17926049248404958-526": (
            [2.7783026695251465, 0.8977275490760803, 43.62732696533203], 1.179502010345459),
        "exchange-node-17926049248404984-532": (
            [2.778303623199463, 0.897727906703949, 36.55004119873047], 0.5016989707946777),
    }

    def transform(node):
        return node.get("components", {}).get("azure.transform", {}).get("data", {})

    basis = transform(nodes.get("captured-world-basis", {}))
    if basis != {"translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": [-1, 1, 1]}:
        raise ValueError("Unexpected atrium coordinate basis")
    for identity, (origin, scale_z) in expected_draws.items():
        draw = nodes.get(identity, {})
        parent = nodes.get(draw.get("parentId"), {})
        if (resources.get(draw.get("resourceId")) != floor_asset or
                transform(draw) != {"translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": [1, 1, 1]} or
                parent.get("parentId") != "captured-world-basis" or
                transform(parent) != {"translation": origin, "rotation": [0, 0, 0], "scale": [1, 1, scale_z]}):
            raise ValueError("Unexpected rear corridor floor layout")

    identity = "rear-corridor-floor-collision"
    if identity in nodes:
        raise ValueError("Rear corridor floor collision is already installed")
    scene["nodes"].append({
        "id": identity,
        "name": "后向通道地面碰撞",
        "resourceId": "",
        "components": {
            "azure.transform": {"type": "azure.transform", "version": 1,
                                "data": {"translation": [0, 0.7985, 38.675]}},
            "azure.rigid-body": {"type": "azure.rigid-body", "version": 3,
                                 "data": {"shape": "box", "halfExtent": [1.2, 0.1, 4.875]}},
            "azure.renderable": {"type": "azure.renderable", "version": 1,
                                  "data": {"visible": False}},
        },
    })


def cloth_depth_material(source, scene, mounts):
    """Select the qualified transparent material bound to the playable character."""
    name = "M_actor_laevat_cloth_03"
    identity = "17024246-ec8a-5c32-b68c-b6f1f9d8ff10"
    _, hero = unique(scene["nodes"], "id", "hero")
    if hero.get("materialSlots", {}).get("name:" + name) != identity or "candidate" not in mounts:
        raise ValueError("服饰三材质绑定与已验收的联合工程不符")

    relative = Path(mounts["candidate"]) / "linear-display-materials/material-3.azurematerial"
    path = source / relative
    metadata = json.loads(path.with_suffix(".azurematerial.azmeta").read_bytes())
    document = json.loads(path.read_bytes())
    materials = document.get("surface", {}).get("materials", [])
    if (metadata.get("id") != identity or document.get("typeId") != "azure.profile" or
            document.get("schemaVersion") != 3 or len(materials) != 1):
        raise ValueError("服饰三材质文档身份与已验收输入不符")

    material = materials[0]
    profile = material.get("extras", {}).get("azureRenderMaterial", {})
    policy = {"schemaVersion": 1, "write": True, "compare": "less-or-equal"}
    if (material.get("name") != name or material.get("alphaMode") != "BLEND" or
            profile.get("schemaVersion") != 2 or profile.get("class") != "fabric" or
            "composite" in profile or profile.get("blendDepth", policy) != policy):
        raise ValueError("服饰三材质需要可用的透明深度配置")
    profile["blendDepth"] = policy
    return relative, document


def prepare(source, destination, logistics_patch=None, *, rear_floor=False, cloth_depth=False):
    source = source.resolve(strict=True)
    destination = destination.resolve()
    if destination.is_relative_to(source.parent):
        raise ValueError("Choose an output directory outside the input project")
    if destination.exists():
        raise FileExistsError(destination)
    project = json.loads(source.read_bytes())
    mounts = {m["name"]: m["path"] for m in project["mounts"]}
    mount_paths = [Path(folder) for folder in mounts.values()]
    if any(path.anchor or ".." in path.parts or not path.parts or
           not (source.parent / path).resolve().is_relative_to(source.parent) or
           not (source.parent / path).is_dir()
           for path in mount_paths):
        raise ValueError("Expected local project mount directories")

    level_mount, level_name = project["startupScene"].split(":/", 1)
    level = (source.parent / mounts[level_mount] / level_name).resolve()
    relative_level = level.relative_to(source.parent)
    scene = json.loads(level.read_bytes())
    if logistics_patch is not None:
        apply_logistics_phase(scene, json.loads(logistics_patch.read_bytes()))
    if rear_floor:
        apply_rear_corridor_floor(scene)
    camera = next(n["components"] for n in scene["nodes"] if n["id"] == "camera")
    follow = camera["azure.third-person-camera"]["data"]
    captured_camera = camera["azure.camera"]["data"]
    if follow["target"] != "hero" or (not captured_camera["enabled"] and not rear_floor):
        raise ValueError("Expected the captured scene camera and a follow camera targeting hero")
    captured_camera["enabled"] = False
    material_patch = cloth_depth_material(source.parent, scene, mounts) if cloth_depth else None

    destination.parent.mkdir(parents=True, exist_ok=True)
    # The published project appears only after every mount has been copied.
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        staged = Path(temporary) / "project"
        staged.mkdir()
        for folder in mounts.values():
            if folder == mounts[level_mount]:
                target = staged / relative_level
                target.parent.mkdir(parents=True, exist_ok=True)
                meta = level.with_name(level.name + ".azmeta")
                shutil.copy2(meta, target.with_name(meta.name))
            else:
                shutil.copytree(source.parent / folder, staged / folder)
        (staged / relative_level).write_bytes((json.dumps(scene, ensure_ascii=False) + "\n").encode())
        if material_patch:
            relative_material, document = material_patch
            (staged / relative_material).write_text(json.dumps(document, ensure_ascii=False) + "\n", encoding="utf-8")
        shutil.copy2(source, staged / source.name)
        deadline = time.monotonic() + 2
        while True:
            if destination.exists():
                raise FileExistsError(destination)
            try:
                staged.rename(destination)
                break
            except PermissionError as error:
                if getattr(error, "winerror", None) not in (5, 32, 33) or time.monotonic() >= deadline:
                    raise
                time.sleep(0.05)
    return destination / source.name


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="Private playable.azureproject")
    parser.add_argument("destination", type=Path, help="New independent project directory")
    parser.add_argument("--logistics-patch", type=Path, help="Verified downward logistics emitter patch")
    parser.add_argument("--rear-floor", action="store_true", help="Install the rear corridor floor collider")
    parser.add_argument("--cloth-depth", action="store_true", help="Enable the qualified transparent fabric depth policy")
    args = parser.parse_args()
    print(prepare(args.source, args.destination, args.logistics_patch, rear_floor=args.rear_floor,
                  cloth_depth=args.cloth_depth))
