"""Stage declarative, self-contained window views on the formal Room project."""

import argparse
import json
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.story_window_materials import DEFAULT_VALIDATOR, stage_materials
from tools.npr_room.story_window_models import stage_models, unique_id


def view_catalog(windows, models):
    if not isinstance(windows, list) or not windows:
        raise ValueError("Expected at least one window view")
    known = {node for model in models for node in model["instances"]}
    assigned, cases = set(), set()
    names = {"open-sky", "coastal-horizon"}
    views = []
    for row in windows:
        if not isinstance(row, dict) or set(row) != {"case", "id", "nodes"}:
            raise ValueError("Expected case, id and nodes in each window view")
        case = row["case"]
        if type(case) is not int or case < 0 or case in cases:
            raise ValueError("Invalid or duplicate window case")
        cases.add(case)
        name = unique_id(row["id"], names)
        nodes = row["nodes"]
        if not isinstance(nodes, list) or not nodes:
            raise ValueError("Each window view needs at least one staged node")
        for node in nodes:
            if not isinstance(node, str) or node not in known or node in assigned:
                raise ValueError("Window views require distinct staged node bindings")
            assigned.add(node)
        views.append({"case": case, "id": name, "nodes": nodes})
    if assigned != known:
        raise ValueError("Every imported window node requires a view")
    return sorted(views, key=lambda row: row["case"])


def stage_ambient_catalog(project, views):
    assets = project / "assets"
    ambient_path = assets / "ambient.lua"
    ambient = ambient_path.read_text(encoding="utf-8")
    required = ("local city_window_node", "local access, wallet, confirmPurchase, cityWindow",
                "function init()", "function update()")
    if any(ambient.count(name) != 1 for name in required):
        raise ValueError("Expected the Room environment entry with its city window controller")
    example = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/room-window.lua"
    definition = example.read_text(encoding="utf-8")
    start = "function new_room_window_catalog("
    stop = "\nlocal room_catalog\n"
    if definition.count(start) != 1 or definition.count(stop) != 1:
        raise ValueError("Expected the shared Room window catalogue function")
    module = start + definition.split(start, 1)[1].split(stop, 1)[0]
    fallback = {"id": "room-default", "nodes": []}
    if any(row["id"] == fallback["id"] for row in views):
        raise ValueError("The first Room environment view is reserved")
    options = [fallback, *({"id": row["id"], "nodes": row["nodes"]} for row in views)]
    wiring = """
local scenery_options = """ + lua_value(options) + """
local normal_ambient_init, normal_ambient_update = init, update
local scenery_catalog

local function sync_city_visibility()
    if cityWindow then
        local node = assert(self:find(city_window_node))
        node:set("azure.renderable", "visible",
            scenery_catalog:active() == "room-default" and cityWindow:active())
    end
end

function init()
    normal_ambient_init()
    scenery_catalog = new_room_window_catalog(self, "room-window-selection", scenery_options)
    sync_city_visibility()
end

function update(dt)
    normal_ambient_update(dt)
    if self:pressed("room-cycle-window-view") then scenery_catalog:cycle() end
    sync_city_visibility()
end
"""
    ambient_path.write_text(ambient.rstrip() + "\n\n" + module.rstrip() + "\n" + wiring,
                            encoding="utf-8", newline="\n")
    project_path = project / "project.azureproject"
    project_document = json.loads(project_path.read_bytes())
    inputs = project_document["runtime"]["input"]
    key = 71
    action = "room-cycle-window-view"
    if action in inputs or any(key in row for row in inputs.values()):
        raise ValueError("Expected a distinct input for the Room window cycle")
    inputs[action] = [key]
    write(project_path, project_document)
    return ambient_path


def stage(room, bindings, output, *, validator=None, profile="example"):
    bindings = bindings.resolve(strict=True)
    manifest = json.loads(bindings.read_bytes())
    version = manifest.get("schemaVersion") if isinstance(manifest, dict) else None
    required = {"schemaVersion", "models", "windows"}
    if type(version) is not int or version not in (1, 2):
        raise ValueError("Unsupported window assembly manifest")
    if version == 2:
        required.add("materialAssets")
        validator = (validator or DEFAULT_VALIDATOR).resolve(strict=True)
    if set(manifest) != required:
        raise ValueError("Expected a window assembly manifest")

    with room_copy(room.resolve(strict=True), output) as candidate:
        assets = candidate / "assets"
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        if profile not in ("example", "ambient"):
            raise ValueError("Unknown Room window catalogue profile")
        materials, imported = None, []
        if version == 2:
            materials, imported = stage_materials(assets, bindings.parent, manifest["materialAssets"],
                                                  validator, candidate.parent)
        models = stage_models(assets, level, bindings.parent, manifest["models"], materials, validator)
        views = view_catalog(manifest["windows"], models)
        if profile == "ambient":
            script_path = stage_ambient_catalog(candidate, views)
        else:
            script_path = assets / "room-window.lua"
            script = script_path.read_text(encoding="utf-8")
            if "ipairs(room_window_catalog_additions or {})" not in script:
                raise ValueError("The room does not expose window catalog assembly")
            options = [{"id": row["id"], "nodes": row["nodes"]} for row in views]
            script_path.write_text("local room_window_catalog_additions = " + lua_value(options) + "\n" + script,
                                   encoding="utf-8", newline="\n")
        write(level_path, level)
        result = {"schemaVersion": version, "manifestSHA256": digest(bindings), "views": views, "models": models,
                  "projectSHA256": digest(candidate / "project.azureproject"),
                  "levelSHA256": digest(level_path), "scriptSHA256": digest(script_path)}
        if version == 2:
            result["materialAssets"] = imported
        write(candidate / "window-catalog-assembly.json", result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("room", "bindings", "output"):
        parser.add_argument("--" + argument, type=Path, required=True)
    parser.add_argument("--material-validator", type=Path, help="AzureMaterialValidator for schema 2")
    parser.add_argument("--room-profile", choices=("example", "ambient"), default="example")
    args = parser.parse_args()
    print(json.dumps(stage(args.room, args.bindings, args.output,
                           validator=args.material_validator, profile=args.room_profile)))


if __name__ == "__main__":
    main()
