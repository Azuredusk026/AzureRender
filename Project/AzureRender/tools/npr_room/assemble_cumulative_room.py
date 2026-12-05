"""Assemble a writable Room from a manifest of digest-locked inputs."""

import argparse
import copy
import json
import re
from pathlib import Path
import shutil
import subprocess
from uuid import NAMESPACE_URL, uuid5

import numpy as np

from tools.npr_room import captured_accessories
from tools.npr_room.glb_reference import reference_document
from tools.npr_room.original_room_lights import apply_captured_lights
from tools.npr_room.pbr_materials import staging_metadata, write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_lights import attach_lights, light_inventory
from tools.npr_room.room_ui_project import room_copy, update_ui_receipts
from tools.npr_room.skinned_mesh_export import UnityScene


def read(path):
    return json.loads(path.read_bytes())


def relative(root, name):
    path = Path(name)
    if path.is_absolute() or path.drive or not path.parts or ".." in path.parts:
        raise ValueError(f"Invalid relative input: {name}")
    target = (root / path).resolve()
    if not target.is_relative_to(root.resolve()):
        raise ValueError(f"Path escapes its room root: {name}")
    return target


def read_locked(roots, entry):
    target = relative(roots[entry["root"]], entry["path"])
    if not target.is_file() or digest(target) != entry["sha256"]:
        raise ValueError(f"Room input digest differs: {entry['path']}")
    return target


def install_light_groups(level, sources, initial):
    if initial not in sources:
        raise ValueError("Unknown initial weather lighting group")
    old_light_nodes = {light["nodeId"] for light in level["lights"]}
    parents = {node.get("parentId") for node in level["nodes"]}
    retained = [node for node in level["nodes"]
                if node["id"] not in old_light_nodes or node.get("resourceId") or node["id"] in parents]
    nodes, lights, groups = [], [], {}
    used = {node["id"] for node in retained}
    for mode, scene in sources.items():
        if not re.fullmatch(r"[A-Za-z][A-Za-z0-9_-]*", mode):
            raise ValueError("Weather groups need portable names")
        ids = [light["nodeId"] for light in scene["lights"]]
        if not ids or len(set(ids)) != len(ids):
            raise ValueError("Each weather light needs its own control node")
        by_id = {node["id"]: node for node in scene["nodes"]}
        group = []
        for original in scene["lights"]:
            node = copy.deepcopy(by_id[original["nodeId"]])
            source_id = node["id"]
            identity = "room-phase-" + mode.lower() + "-" + source_id
            if identity in used or node.get("parentId"):
                raise ValueError("Weather light controls need distinct root nodes")
            used.add(identity)
            active = mode == initial and original.get("enabled", True)
            node["id"] = identity
            node["components"]["azure.light-control"] = {
                "type": "azure.light-control", "version": 1, "data": {"enabled": active}}
            nodes.append(node)
            lights.append(original | {"id": identity, "nodeId": identity, "enabled": active})
            if original.get("enabled", True):
                group.append(identity)
        groups[mode] = group
    level.update(nodes=retained + nodes, lights=lights)
    return groups


def install_weather(spec, level, inputs, assets):
    groups = {}
    for mode, key in spec["profiles"].items():
        if key is None:
            groups[mode] = level
        elif isinstance(key, dict):
            inventory = light_inventory(UnityScene(inputs[key["scene"]]))
            selected = [row for row in inventory if row["fileID"] in key["lightIds"]]
            if len(selected) != len(key["lightIds"]) or any(not row["enabled"] or row["intensity"] <= 0
                                                           for row in selected):
                raise ValueError("Unavailable serialized source light")
            for lamp in selected:
                color = np.asarray(lamp["color"])
                lamp["color"] = np.where(color < .04045, color / 12.92, ((color + .055) / 1.055) ** 2.4).tolist()
            candidate = {"lights": [], "nodes": []}
            attach_lights(candidate, selected)
            groups[mode] = candidate
        else:
            record = read(inputs[key])
            if record["weather"] != mode:
                raise ValueError("Source weather identity differs")
            candidate = {"lights": [], "nodes": []}
            apply_captured_lights(candidate, record, record["environment"]["lightsUseLinearIntensity"])
            groups[mode] = candidate
    compiled = install_light_groups(level, groups, spec["initial"])
    level["renderSettings"]["sceneLighting"] = True
    selector = spec["selector"]
    modes = spec["modeTable"]
    if not all(re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", identifier) for identifier in (selector, modes)):
        raise ValueError("Invalid Lua weather entry point")
    tables = ", ".join("[" + json.dumps(mode) + "]={" + ",".join(map(json.dumps, ids)) + "}"
                       for mode, ids in compiled.items())
    script = relative(assets, spec["script"])
    program = script.read_text(encoding="utf-8")
    if program.count("local function " + selector + "(") != 1:
        raise ValueError("Room weather selector has changed")
    extension = f'''
local authoredLightGroups = {{{tables}}}
local previousWeatherSelector = {selector}
{selector} = function(index)
    previousWeatherSelector(index)
    local selectedMode = {modes}[index]
    for mode, ids in pairs(authoredLightGroups) do
        for _, id in ipairs(ids) do
            assert(self:find(id)):set("azure.light-control", "enabled", mode == selectedMode)
        end
    end
end
'''
    script.write_text(program + extension, encoding="utf-8", newline="\n")
    return compiled


def install_interface(spec, room, inputs, project):
    assets = room / "assets"
    changes = {}
    for entry in spec["files"]:
        target = relative(assets, entry["asset"])
        incoming = inputs[entry["source"]]
        before = digest(target) if target.exists() else None
        ancestor = inputs[entry["ancestor"]] if "ancestor" in entry else None
        if target.exists() and (target.stat().st_nlink != 1 or ancestor is None):
            raise ValueError(f"Interface replacement needs an independent target and common source: {target}")
        if ancestor and before != digest(ancestor):
            result = subprocess.run(["git", "merge-file", "-p", target, ancestor, incoming],
                                    capture_output=True, check=False)
            if result.returncode:
                raise ValueError(f"Conflicting room interface edits: {entry['asset']}")
            if len(result.stdout) > 1024**2:
                raise ValueError("Merged interface program exceeds the runtime byte budget")
            target.write_bytes(result.stdout)
        elif ancestor:
            shutil.copyfile(incoming, target)
        else:
            copy_room_asset(incoming, target)
        if "receiptField" in entry:
            changes[entry["receiptField"]] = (before, digest(target))
    update_ui_receipts(room, **changes)
    source_project = read(inputs[spec["project"]])
    for action in spec["actions"]:
        source = source_project["runtime"]["input"][action]
        current = project["runtime"]["input"].setdefault(action, source)
        if current != source:
            raise ValueError(f"Conflicting room interface action: {action}")


def mount_actor(spec, level, assets, inputs):
    actor, = (row for row in level["nodes"] if row["id"] == spec["node"])
    resource, = (row for row in level["resources"] if row["id"] == actor["resourceId"])
    old = relative(assets, resource["asset"].removeprefix("assets:/"))
    model = reference_document(old)
    clips = len(model.get("animations", []))
    observation = inputs[spec["observation"]]
    receipt = captured_accessories.install(observation, model, inputs[spec["meshes"]], inputs[spec["images"]],
                                          old.parent, paths=spec["paths"], material_overrides=spec["materialSlots"],
                                          bundle="live-accessories")
    if receipt["count"] != len(spec["paths"]) or len(model.get("animations", [])) != clips:
        raise ValueError("Room accessories must preserve the bound character animations")
    wrapped = old.with_name(old.stem + "-with-accessories.gltf")
    write(wrapped, model)
    staging_metadata(wrapped, uuid5(NAMESPACE_URL, "room-rig-accessories:" + digest(observation) + ":" + digest(old)).hex, [],
                     retain_source_snapshot=False)
    resource["asset"] = "assets:/" + wrapped.relative_to(assets).as_posix()
    actor.setdefault("materialSlots", {}).update(receipt["materialSlots"])
    old_nodes = {row["id"]: row for row in level["nodes"]}
    for identity in spec["replaces"]:
        old_nodes[identity]["components"]["azure.renderable"]["data"]["visible"] = False
    return receipt | {"animations": clips}


def apply_material_slots(level, spec, donor):
    destination = {row["id"]: row for row in level["nodes"]}
    origins = {row["id"]: row for row in donor["nodes"]}
    for identity, slots in spec.items():
        node = destination[identity]
        assignments = origins[identity]["materialSlots"]
        if node["resourceId"] != origins[identity]["resourceId"]:
            raise ValueError(f"Captured material source geometry differs: {identity}")
        for slot in slots:
            node.setdefault("materialSlots", {})[slot] = assignments[slot]


def assemble(manifest, output):
    contract = read(manifest)
    if contract["schemaVersion"] != 1:
        raise ValueError("Unsupported cumulative Room manifest")
    roots = {name: Path(path).resolve(strict=True) for name, path in contract["roots"].items()}
    inputs = {name: read_locked(roots, entry) for name, entry in contract["inputs"].items()}
    base = inputs["baseProject"].parent
    output = output.resolve()
    if any(output.is_relative_to(root) for root in roots.values()):
        raise ValueError("Use an independent output outside the read-only room inputs")
    with room_copy(base, output) as room:
        level_path = relative(room, contract["level"])
        assert digest(level_path) == digest(inputs["baseLevel"])
        project_path = room/"project.azureproject"
        level, project = read(level_path), read(project_path)
        install_interface(contract["interface"], room, inputs, project)
        assets = room/"assets"
        accessory = mount_actor(contract["accessories"], level, assets, inputs)
        apply_material_slots(level, contract["desk"]["slots"], read(inputs[contract["desk"]["donor"]]))
        lights = install_weather(contract["weather"], level, inputs, assets)
        catalog = read(inputs["windowCatalog"])
        graph = read(inputs[contract["bookGraph"]])
        events = [event for track in graph["eventTracks"] for event in track["events"]]
        if not all(name in {event["name"] for event in events} for name in contract["bookEvents"]):
            raise ValueError("Source book events are absent from the cumulative body graph")
        write(room/"window-catalog-assembly.json", catalog)
        write(level_path, level)
        write(project_path, project)
        receipt = {"schemaVersion": 1, "manifestSHA256": digest(manifest), "accessories": accessory,
                   "deskSlots": sum(map(len, contract["desk"]["slots"].values())), "weather": lights,
                   "bodyGraphStates": len(graph["states"]), "sourceEvents": len(events), "windows": len(catalog["views"]),
                   "projectSHA256": digest(project_path), "levelSHA256": digest(level_path)}
        write(room/"cumulative-room-receipt.json", receipt)
    return receipt


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--manifest", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(assemble(args.manifest, args.output)))
