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


def stage(room, bindings, output, *, validator=None):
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
        level_path, script_path = assets / "room.azurelevel", assets / "room-window.lua"
        level = json.loads(level_path.read_bytes())
        script = script_path.read_text(encoding="utf-8")
        if "ipairs(room_window_catalog_additions or {})" not in script:
            raise ValueError("The room does not expose window catalog assembly")
        materials, imported = None, []
        if version == 2:
            materials, imported = stage_materials(assets, bindings.parent, manifest["materialAssets"],
                                                  validator, candidate.parent)
        models = stage_models(assets, level, bindings.parent, manifest["models"], materials, validator)
        views = view_catalog(manifest["windows"], models)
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
    args = parser.parse_args()
    print(json.dumps(stage(args.room, args.bindings, args.output, validator=args.material_validator)))


if __name__ == "__main__":
    main()
