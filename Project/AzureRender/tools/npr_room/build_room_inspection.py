"""Add an independent inspection action to a room's existing project mounts."""

import argparse
import json
from pathlib import Path

from tools.bind_animation_actions import TRACK, lua, read_json

MOUNT = "inspection"
VARIANT = "room-inspection"
LEVELS = ("boot", "asset-load", "entry", "transition", "room")
CLOCK = "room-inspection-clock"
MARKER = "room-inspection-marker"
INPUT = "room-inspection"
WINDOW_INPUT = "room-window-readiness"
CONTROL_KEYS = {INPUT: [73], WINDOW_INPUT: [89]}
ACTION_SECONDS = .48
PULSE_SECONDS = .20

DRIVER = """
local player, window, marker, shown

function init()
    window = assert(self:find(window_node))
    marker = assert(self:find("room-inspection-marker"))
    player = new_bound_action_player(self, {"room-inspection-clock"}, "idle", inspection_actions)
    shown = false
end

function update(delta)
    if self:pressed("room-window-readiness") then
        local ready = window:get("azure.animator", "state") == "ready"
        window:set("azure.animator", "state", ready and "locked" or "ready")
    end
    player:update(delta)
    local visible = marker:get("azure.animator", "state") == "pulse"
    if visible ~= shown then
        marker:set("azure.renderable", "visible", visible)
        shown = visible
    end
end
"""


def reference(file):
    return f"{MOUNT}:/{file}"


def component(kind, *, version=1, **fields):
    return {"type": kind, "version": version, "data": fields}


def one_shot(state, seconds):
    return {"schemaVersion": 3, "initial": "idle", "transitions": [],
            "states": [{"name": "idle", "clip": 0, "loop": True},
                       {"name": state, "clip": 1, "loop": False}],
            "timeline": [{"from": state, "to": "idle", "afterSeconds": seconds, "publishState": True}]}


def install(project, chair_id, window_id):
    project = project.resolve(strict=True)
    root = project.parent
    descriptor = read_json(project)
    variant = root / f"{VARIANT}.azureproject"
    extension = root / VARIANT
    if variant.exists() or extension.exists():
        raise FileExistsError(f"Room inspection is already installed: {variant}")
    if descriptor["startupScene"] != "assets:/boot.azurelevel":
        raise ValueError("Expected the room's ordinary boot entry")
    asset_mounted = [item for item in descriptor["mounts"] if item["name"] == "assets"]
    if len(asset_mounted) != 1 or any(entry["name"] == MOUNT for entry in descriptor["mounts"]):
        raise ValueError("Expected an existing assets mount and an available inspection mount")
    assets = (root / asset_mounted[0]["path"]).resolve(strict=True)
    if assets == root or not assets.is_relative_to(root):
        raise ValueError("Room assets must be inside the project's source directory")

    levels = {name: read_json(assets / f"{name}.azurelevel") for name in LEVELS}
    room = levels["room"]
    nodes = {node["id"]: node for node in room["nodes"]}
    chair = nodes[chair_id]["components"]["azure.animator"]["data"]
    window = nodes[window_id]["components"]
    if chair_id == window_id or not chair.get("enabled", True) or not chair.get("asset") or not chair.get("state"):
        raise ValueError("The chair requires a live animator with an authored state")
    if "azure.animator" in window or "azure.transform" not in window:
        raise ValueError("Expected a window node with a transform and an available state slot")
    if CLOCK in nodes or MARKER in nodes or any(asset["id"] == MARKER for asset in room["resources"]):
        raise ValueError("The room already uses an inspection node or resource ID")
    cameras = [node["id"] for node in room["nodes"] if "azure.camera" in node["components"]
               and node["components"]["azure.camera"]["data"].get("enabled", True)]
    if len(cameras) != 1:
        raise ValueError("Expected one active room camera for the inspection marker")

    bindings = descriptor["runtime"]["input"]
    used_keys = {key for keys in bindings.values() for key in keys}
    if any(action in bindings or used_keys.intersection(keys) for action, keys in CONTROL_KEYS.items()):
        raise ValueError("Inspection keys I and Y must be available")
    bindings.update(CONTROL_KEYS)
    descriptor["mounts"].append({"name": MOUNT, "path": VARIANT})
    descriptor["startupScene"] = reference("boot.azurelevel")
    descriptor["id"] += "-inspection"
    descriptor["name"] += " - Room inspection"

    window["azure.animator"] = component("azure.animator", version=3, state="locked")
    room["resources"].append({"id": MARKER, "asset": "engine:/assets_public/scene_inspector/assets/cube.gltf"})
    room["nodes"].extend((
        {"id": CLOCK, "components": {
            "azure.animator": component("azure.animator", version=3, asset=reference("clock.json"), state="idle"),
            "azure.script": component("azure.script", asset=reference("driver.lua")),
        }},
        {"id": MARKER, "resourceId": MARKER, "parentId": cameras[0], "components": {
            "azure.animator": component("azure.animator", version=3, asset=reference("marker.json"), state="idle"),
            "azure.renderable": component("azure.renderable", visible=False),
            "azure.transform": component("azure.transform", translation=[.16, -.12, -.80], scale=[.025] * 3),
        }},
    ))
    actions = [{"input": INPUT, "state": "checking", "afterSeconds": ACTION_SECONDS, "blendSeconds": 0,
                "requires": [{"node": chair_id, "states": [chair["state"]]},
                             {"node": window_id, "states": ["ready"]}],
                "events": [{"node": MARKER, "state": "pulse", "time": .10}]}]
    driver = (TRACK.read_text(encoding="utf-8") + "\nlocal window_node = " + lua(window_id)
              + "\nlocal inspection_actions = " + lua(actions) + "\n" + DRIVER)

    startup = (assets / "startup-flow.lua").read_text(encoding="utf-8")
    for level in LEVELS[:-1]:
        scripts = [node["components"]["azure.script"]["data"] for node in levels[level]["nodes"]
                   if "azure.script" in node["components"]]
        if [script["asset"] for script in scripts] != ["assets:/startup-flow.lua"]:
            raise ValueError(f"Expected the ordinary startup controller in {level}")
        scripts[0]["asset"] = reference("startup-flow.lua")
    for level in LEVELS[1:]:
        filename = f"{level}.azurelevel"
        expected = f'"assets:/{filename}"'
        if startup.count(expected) != 1:
            raise ValueError(f"Expected one startup route to {filename}")
        startup = startup.replace(expected, f'"{reference(filename)}"')

    files = {extension / f"{level}.azurelevel": data for level, data in levels.items()}
    files[extension / "clock.json"] = one_shot("checking", ACTION_SECONDS)
    files[extension / "marker.json"] = one_shot("pulse", PULSE_SECONDS)
    files = {path: json.dumps(data, ensure_ascii=False) + "\n" for path, data in files.items()}
    files[extension / "driver.lua"] = driver
    files[extension / "startup-flow.lua"] = startup
    files[variant] = json.dumps(descriptor, ensure_ascii=False, indent=2) + "\n"

    extension.mkdir()
    created = []
    try:
        for path, data in files.items():
            with path.open("x", encoding="utf-8", newline="\n") as stream:
                created.append(path)
                stream.write(data)
    except (OSError, UnicodeError):
        for path in reversed(created):
            path.unlink()
        extension.rmdir()
        raise
    return variant


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--chair", required=True)
    parser.add_argument("--window", required=True)
    args = parser.parse_args()
    print(install(args.project, args.chair, args.window))
