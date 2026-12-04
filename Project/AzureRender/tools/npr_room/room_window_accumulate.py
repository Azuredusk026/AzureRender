"""Extend a mounted Room window catalogue and expose its formal environment entry."""

import json
from pathlib import Path

from tools.npr_room.assemble_room_window_catalog import view_catalog
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.story_window_materials import BUNDLE, stage_materials
from tools.npr_room.story_window_models import stage_models


def merge_views(mounted, additions):
    views = {row["case"]: row for row in mounted}
    known_ids = {row["id"] for row in mounted}
    nodes = {node for row in mounted for node in row["nodes"]}
    if len(views) != len(mounted) or len(known_ids) != len(mounted):
        raise ValueError("Mounted Room views require distinct source cases and scene IDs")
    if len(nodes) != sum(len(row["nodes"]) for row in mounted):
        raise ValueError("Mounted Room renderers require exclusive window views")
    for row in additions:
        case, identity = row["case"], row["id"]
        current = views.get(case)
        if (current and current["id"] != identity) or (not current and identity in known_ids):
            raise ValueError("A Room window case needs a stable scene ID")
        if nodes.intersection(row["nodes"]):
            raise ValueError("A renderer requires an exclusive window view")
        views[case] = {**row, "nodes": [*(current["nodes"] if current else []), *row["nodes"]]}
        known_ids.add(identity)
        nodes.update(row["nodes"])
    return [views[case] for case in sorted(views)]


def settings(assets, project, views):
    prefix = "local scenery_options = "
    path = assets / "ambient.lua"
    source = path.read_text(encoding="utf-8")
    left, marker, right = source.partition(prefix)
    config, _, code = right.partition("\n")
    if not marker or not config.startswith("{") or prefix in code:
        raise ValueError("Expected one mounted Room scenery configuration")
    options = [{"id": "room-default", "nodes": []}]
    options.extend({"id": row["id"], "nodes": row["nodes"]} for row in views)
    actions = {"room-select-window-" + row["id"]: row["id"] for row in views}

    old = '    if self:pressed("room-cycle-window-view") then scenery_catalog:cycle() end'
    new = '''    if self:pressed("room-cycle-window-view") or self:pressed("room-cycle-window-menu") then
        scenery_catalog:cycle()
    end
    for action, id in pairs(scenery_actions) do
        if self:pressed(action) then scenery_catalog:select(id); break end
    end
    local current = scenery_catalog:active() or "room-default"
    if current ~= menu_selection then
        menu_selection = current
        local case = current:match("^reference%-window%-(%d+)$")
        self:ui_text("room-cycle-window-menu", case and ("Window view " .. case) or "Window view")
    end'''
    if code.count(old) == 1:
        code = code.replace(old, new)
        code = "local menu_selection\n" + code
    elif code.count(new) != 1:
        raise ValueError("Expected the formal Room window entry")
    if "local scenery_actions = " in left:
        head, _, _ = left.rpartition("local scenery_actions = ")
        left = head
    path.write_text(left+"local scenery_actions = "+lua_value(actions)+"\n"+
                    prefix+lua_value(options)+"\n"+code, encoding="utf-8", newline="\n")

    runtime = project["runtime"]["input"]
    if any(runtime.get(action, []) for action in (*actions, "room-cycle-window-menu")):
        raise ValueError("Expected the Room window menu actions to use UI input")
    for action in (*actions, "room-cycle-window-menu"):
        runtime.setdefault(action, [])
    markup = assets / "timer.rml"
    tag = '<button id="room-cycle-window-menu" data-action="room-cycle-window-menu">Window view</button>'
    html = markup.read_text(encoding="utf-8")
    anchor = '<div id="ambient-panel" style="display: none;">'
    if html.count(tag) == 0 and html.count(anchor) == 1:
        markup.write_text(html.replace(anchor, anchor+"\n"+tag), encoding="utf-8", newline="\n")
    elif html.count(tag) != 1:
        raise ValueError("Expected the formal Room environment panel")


def extend(room, previous, manifest, output, validator):
    prior = json.loads(previous.read_bytes())
    candidate = json.loads(manifest.read_bytes())
    if candidate.get("schemaVersion") != 2:
        raise ValueError("An accumulating Room window catalogue needs schema 2")
    manifest_sum = digest(manifest)
    with room_copy(room, output) as safe:
        project_path = safe / "project.azureproject"
        assets = safe / "assets"
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        baseline = {node["id"] for node in level["nodes"]}
        if any(node not in baseline for row in prior["views"] for node in row["nodes"]):
            raise ValueError("The prior catalogue does not match the mounted room")
        materials, imported = stage_materials(assets, manifest.parent, candidate["materialAssets"], validator,
                                              safe.parent, bundle=BUNDLE + "-" + manifest_sum[:12])
        models = stage_models(assets, level, manifest.parent, candidate["models"], materials, validator)
        views = merge_views(prior["views"], view_catalog(candidate["windows"], models))
        project = json.loads(project_path.read_bytes())
        settings(assets, project, views)
        write(project_path, project)
        write(level_path, level)
        result = {"schemaVersion": 2,"views": views,"models": [*prior["models"], *models],
                  "materialAssets": [*prior["materialAssets"], *imported], "priorSHA256": digest(previous),
                  "manifestSHA256": manifest_sum,"projectSHA256": digest(project_path),
                  "layoutSHA256": digest(level_path),"scriptSHA256": digest(assets/"ambient.lua")}
        write(safe/"window-catalog-assembly.json", result)
    return result
