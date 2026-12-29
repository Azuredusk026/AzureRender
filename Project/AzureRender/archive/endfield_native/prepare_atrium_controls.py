"""Materialize a private atrium project with the gameplay follow camera selected."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import struct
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


def apply_rear_portal_wall(scene):
    """Use the captured opaque portal mesh as a static collider."""
    _, draw = unique(scene["nodes"], "id", "exchange-node-17926049248406303-733")
    _, parent = unique(scene["nodes"], "id", draw["parentId"])
    _, basis = unique(scene["nodes"], "id", "captured-world-basis")
    _, resource = unique(scene["resources"], "id", draw["resourceId"])
    asset = "b0605a6a-8344-43ee-a18d-436bad176c9a"
    scale = [1, 1, 1]
    origin = [-0.07227212190628052, 1.061997413635254, 37.1617546081543]
    yaw = 5.008955668017734e-06
    if (resource.get("asset") != asset or
            draw["components"]["azure.renderable"]["data"] != {"primitiveIndex": 0, "visible": True} or
            draw["components"]["azure.transform"]["data"] != {
                "translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": scale} or
            parent.get("parentId") != basis["id"] or
            parent["components"]["azure.transform"]["data"] != {
                "translation": origin, "rotation": [180, yaw, 180], "scale": scale} or
            basis.get("parentId") or basis["components"]["azure.transform"]["data"] != {
                "translation": [0, 0, 0], "rotation": [0, 0, 0], "scale": [-1, 1, 1]}):
        raise ValueError("Unexpected rear portal mesh or transform")

    identity = "rear-portal-wall-collision"
    if any(node["id"] == identity for node in scene["nodes"]):
        raise ValueError("Rear portal wall collision is already installed")
    # The physics loader consumes the local transform. Bake the captured basis into this root node.
    scene["nodes"].append({
        "id": identity,
        "name": "后门廊墙体碰撞",
        "resourceId": "",
        "components": {
            "azure.transform": {"type": "azure.transform", "version": 1,
                                "data": {"translation": [-origin[0], origin[1], origin[2]],
                                         "rotation": [0, yaw, 0], "scale": [1, 1, -1]}},
            "azure.rigid-body": {"type": "azure.rigid-body", "version": 3,
                                 "data": {"shape": "mesh", "mesh": asset}},
            "azure.renderable": {"type": "azure.renderable", "version": 1,
                                  "data": {"visible": False}},
        },
    })


def configure_rail_contact(project, mounts, scene):
    """Extend the atrium rail's lower collision surface and fit the camera probe."""
    _, railing = unique(scene["nodes"], "id", "native-railing-collision")
    rail_body = railing["components"]["azure.rigid-body"]["data"]
    if rail_body.get("mesh") != "assets:/native-railing-collision.glb":
        raise ValueError("Unexpected atrium rail binding")
    _, camera = unique(scene["nodes"], "id", "camera")
    follow = camera["components"]["azure.third-person-camera"]["data"]
    if follow.get("target") != "hero":
        raise ValueError("Expected a follow camera targeting hero")

    mesh = project / mounts["assets"] / "native-railing-collision.glb"
    data = bytearray(mesh.read_bytes())
    if hashlib.sha256(data).hexdigest() != "db2b66649f9d08e58840861f9e26de5a6de2a3ded05f67d05f047dc42976a766":
        raise ValueError("Unexpected atrium rail collision mesh")
    json_length = struct.unpack_from("<I", data, 12)[0]
    gltf = json.loads(data[20:20 + json_length])
    attribute = gltf["meshes"][0]["primitives"][0]["attributes"]["POSITION"]
    accessor = gltf["accessors"][attribute]
    view = gltf["bufferViews"][accessor["bufferView"]]
    start = 28 + json_length + view["byteOffset"] + accessor.get("byteOffset", 0)
    bottom = top = 0
    for vertex in range(accessor["count"]):
        offset = start + vertex * view.get("byteStride", 12) + 4
        height = struct.unpack_from("<f", data, offset)[0]
        if abs(height - 1.17) < .00001:
            struct.pack_into("<f", data, offset, 1.01)
            bottom += 1
        elif abs(height - 1.28261) < .00001:
            struct.pack_into("<f", data, offset, 1.90)
            top += 1
    if (bottom, top) != (324, 324):
        raise ValueError("Unexpected atrium rail collision topology")

    temporary = mesh.with_suffix(".staged")
    with temporary.open("xb") as stream:
        stream.write(data)
    temporary.replace(mesh)
    follow["collisionRadius"] = .14


def read_asset_source(directory, mounts, *, materials_only=False, selected=()):
    """Read asset and sidecar pairs addressed by project mount paths."""
    directory = directory.resolve(strict=True)
    kind = "material" if materials_only else "asset"
    pattern = "*.azurematerial" if materials_only else "*"
    assets = sorted(directory.rglob(pattern)) if not selected else [directory / file for file in selected]
    updates = {}
    for asset in assets:
        if not asset.is_file():
            if selected:
                raise FileNotFoundError(asset)
            continue
        if asset.suffix == ".azmeta":
            continue
        mount, *relative = asset.relative_to(directory).parts
        if mount not in mounts or not relative:
            raise ValueError(f"Source requires a project mount directory: {asset}")
        sidecar = asset.with_name(asset.name + ".azmeta")
        if not sidecar.is_file():
            raise ValueError(f"Missing {kind} sidecar: {sidecar}")
        target = Path(mounts[mount], *relative)
        updates[target] = asset.read_bytes()
        updates[target.with_name(target.name + ".azmeta")] = sidecar.read_bytes()
    if not updates:
        raise ValueError(f"No {kind} files in source: {directory}")
    return updates


def install_foot_plant(source, mounts, scene, target, updates, foot_plant_profile):
    profile = json.loads(foot_plant_profile.read_bytes())
    if not isinstance(profile, dict) or profile.get("schemaVersion") != 1:
        raise ValueError("Foot plant profile must use schema version one")
    _, actor = unique(scene["nodes"], "id", target)
    animator = actor["components"]["azure.animator"]["data"]
    mount, separator, virtual_path = animator["asset"].partition(":/")
    relative = Path(virtual_path)
    if (not separator or mount not in mounts or not relative.parts or relative.anchor
            or ".." in relative.parts or not animator.get("locomotion")):
        raise ValueError("Foot plant requires an authored locomotion graph")
    graph_path = Path(mounts[mount]) / relative
    raw_graph = updates.get(graph_path)
    if raw_graph is None:
        raw_graph = (source.parent / graph_path).read_bytes()
    graph = json.loads(raw_graph)
    if graph.get("schemaVersion") != 2 or not isinstance(graph.get("locomotion"), dict):
        raise ValueError("Expected a schema version two locomotion graph")
    if "footPlant" in graph and graph["footPlant"] != profile:
        raise ValueError("Locomotion graph already references another foot plant profile")
    graph["footPlant"] = profile
    updates[graph_path] = (json.dumps(graph, ensure_ascii=False, indent=2) + "\n").encode()


def link_immutable_asset(source, destination):
    suffix = Path(source).suffix.lower()
    if suffix in {".glb", ".dds", ".png", ".jpg", ".jpeg", ".azenv", ".aziv", ".azlut",
                  ".azoa", ".azic", ".azfog", ".wav", ".ogg", ".ttf", ".otf"}:
        return os.link(source, destination)
    return shutil.copy2(source, destination)


def prepare(source, destination, logistics_patch=None, *, rear_floor=False, rear_wall=False, cloth_depth=False,
            rail_contact=False, hair_shadow_depth=False, body_base_color=False,
            material_source=None, asset_source=None, foot_plant_profile=None,
            camera_collision_radius=None, link_immutable_inputs=False):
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
    if rear_wall:
        apply_rear_portal_wall(scene)
    camera = next(n["components"] for n in scene["nodes"] if n["id"] == "camera")
    follow = camera["azure.third-person-camera"]["data"]
    captured_camera = camera["azure.camera"]["data"]
    if (follow["target"] != "hero" or
            (not captured_camera["enabled"] and not (rear_floor or rear_wall or rail_contact))):
        raise ValueError("Expected the captured scene camera and a follow camera targeting hero")
    captured_camera["enabled"] = False
    if camera_collision_radius is not None and not .01 <= camera_collision_radius <= 2:
        raise ValueError("Follow camera radius must be between 0.01 and 2 metres")
    asset_updates = {}
    roots = (asset_source,) if isinstance(asset_source, Path) else asset_source or ()
    material_files = [
        f"candidate/linear-display-materials/material-{index}.azurematerial"
        for enabled, index in ((cloth_depth, 3), (hair_shadow_depth, 10), (body_base_color, 0)) if enabled
    ]
    sources = [(material_source, True, ()), *((root, False, ()) for root in roots)]
    if material_files:
        bundled_materials = Path(__file__).resolve().parents[2] / "examples/endfield-atrium/production-materials"
        sources.append((bundled_materials, True, material_files))
    for directory, materials_only, selected in sources:
        if directory is None:
            continue
        assets = read_asset_source(directory, mounts, materials_only=materials_only, selected=selected)
        conflicts = [path for path in asset_updates.keys() & assets.keys() if asset_updates[path] != assets[path]]
        if conflicts:
            raise ValueError(f"Multiple sources for staged asset: {min(conflicts)}")
        asset_updates.update(assets)
    if foot_plant_profile is not None:
        install_foot_plant(source, mounts, scene, follow["target"], asset_updates, foot_plant_profile)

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
                if link_immutable_inputs:
                    shutil.copytree(source.parent / folder, staged / folder, copy_function=link_immutable_asset)
                else:
                    shutil.copytree(source.parent / folder, staged / folder)
        if rail_contact:
            configure_rail_contact(staged, mounts, scene)
        if camera_collision_radius is not None:
            follow["collisionRadius"] = camera_collision_radius
        (staged / relative_level).write_bytes((json.dumps(scene, ensure_ascii=False) + "\n").encode())
        for asset, payload in asset_updates.items():
            target = staged / asset
            target.parent.mkdir(parents=True, exist_ok=True)
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as output:
                output.write(payload)
                replacement = Path(output.name)
            replacement.replace(target)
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
    parser.add_argument("--rear-wall", action="store_true", help="Install the rear portal wall collider")
    parser.add_argument("--portal-pillars", action="store_true", help=argparse.SUPPRESS)
    parser.add_argument("--cloth-depth", action="store_true", help="Enable the qualified transparent fabric depth policy")
    parser.add_argument("--rail-contact", action="store_true", help="Install the atrium rail collision profile")
    parser.add_argument("--hair-shadow-depth", action="store_true", help="Use the qualified skinned hair shadow depth profile")
    parser.add_argument("--body-base-color", action="store_true", help="Use the qualified source tint for the playable character skin")
    parser.add_argument("--material-source", type=Path, help="Directory of complete materials grouped by project mount")
    parser.add_argument("--asset-source", type=Path, action="append",
                        help="Directory of assets and sidecars grouped by project mount (repeatable)")
    parser.add_argument("--foot-plant-profile", type=Path, help="Contact profile for the follow target's locomotion graph")
    parser.add_argument("--camera-collision-radius", type=float, help="Follow camera collision radius in metres")
    parser.add_argument("--link-immutable-inputs", action="store_true", help="Share immutable asset files on the same volume")
    args = parser.parse_args()
    if args.portal_pillars:
        parser.error("--portal-pillars retired. Use assets_private/physics-production/atrium/playable.azureproject "
                     "as the source, or bind the mesh collider on the source scene node before preparation.")
    print(prepare(args.source, args.destination, args.logistics_patch, rear_floor=args.rear_floor,
                  rear_wall=args.rear_wall, cloth_depth=args.cloth_depth,
                  rail_contact=args.rail_contact, hair_shadow_depth=args.hair_shadow_depth,
                  body_base_color=args.body_base_color,
                  material_source=args.material_source, asset_source=args.asset_source,
                  foot_plant_profile=args.foot_plant_profile, camera_collision_radius=args.camera_collision_radius,
                  link_immutable_inputs=args.link_immutable_inputs))
