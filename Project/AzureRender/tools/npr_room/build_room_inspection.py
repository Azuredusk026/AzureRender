"""Add an independent inspection action to a room's existing project mounts."""

import argparse
import json
import math
from pathlib import Path

from tools.bind_animation_actions import TRACK, lua, read_json
from tools.npr_room.window_rain import RAIN, WEATHER_INPUT, rain_asset

MOUNT = "inspection"
VARIANT = "room-inspection"
POSE_VARIANT = "room-pose-study"
WEATHER_VARIANT = "room-weather-study"
WEATHER_SCRIPT = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/room-weather.lua"
FIGURE = "room-study-figure"
FIGURE_ASSET = "engine:/assets_public/resource_validation/game/assets/character.gltf"
POSE_PAUSE = "room-look-pause"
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



POSE_DRIVER = """
local inspection_init, inspection_update = init, update
local figure, look_paused

local function apply_pose(delta)
    local rows = {}
    for _, layer in ipairs(study_layers) do
        if layer.id ~= "look" or not look_paused then
            layer.seconds = (layer.seconds + delta) % layer.period
        end
        local phase = layer.seconds / layer.period
        local weight = 1 - math.abs(2 * phase - 1)
        rows[#rows + 1] = string.format('{"id":"%s","weight":%.9f,"bones":%s}',
            layer.id, weight, layer.bones_json)
    end
    local pose = string.format(
        '{"schemaVersion":3,"id":"room-study","skeletonFingerprint":"%s","boneLayers":[%s]}',
        study_fingerprint, table.concat(rows, ","))
    figure:set("azure.animator", "expression", pose)
end

function init()
    inspection_init()
    figure = assert(self:find("room-study-figure"))
    look_paused = false
    for _, layer in ipairs(study_layers) do layer.seconds = 0 end
    apply_pose(0)
end

function update(delta)
    inspection_update(delta)
    if self:pressed("room-look-pause") then look_paused = not look_paused end
    apply_pose(delta)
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


def add_pose_study(room, camera, report):
    fingerprint = report["skeletonFingerprint"]
    if not fingerprint.startswith("expression-v1-fnv64:"):
        raise ValueError("Expected a skeleton inspection report for the public figure")
    paths = {bone["name"]: bone["path"] for bone in report["nodes"]}
    definitions = []
    for layer, bone, period, axis, degrees in (
        ("look", "head", 1.20, 1, 30),
        ("breath", "spine", .65, 0, 22),
        ("hand", "right-hand", .90, 2, 18),
        ("step", "left-foot", 1.45, 0, 14),
    ):
        angle = math.radians(degrees) / 2
        rotation = [0, 0, 0, math.cos(angle)]
        rotation[axis] = math.sin(angle)
        bones_json = json.dumps([{"path": paths[bone], "rotation": rotation}], separators=(",", ":"))
        definitions.append({"id": layer, "period": period, "bones_json": bones_json})
    room["resources"].append({"id": FIGURE, "asset": FIGURE_ASSET})
    room["nodes"].append({"id": FIGURE, "resourceId": FIGURE, "parentId": camera, "components": {
        "azure.animator": component("azure.animator", version=3, asset=reference("figure.json"), state="idle"),
        "azure.transform": component("azure.transform", translation=[-.26, -.19, -.88],
                                     rotation=[0, 180, 0], scale=[.18] * 3),
    }})
    return ("\nlocal study_fingerprint = " + lua(fingerprint)
            + "\nlocal study_layers = " + lua(definitions) + "\n" + POSE_DRIVER)


def add_weather_study(room, window_id):
    room["resources"].append({"id": RAIN, "asset": reference("window-rain.gltf")})
    # Window-local plane just outside the integrated room's opaque frame.
    room["nodes"].append({"id": RAIN, "resourceId": RAIN, "parentId": window_id, "components": {
        "azure.animator": component("azure.animator", version=3, asset=reference("weather.json"), state="rain"),
        "azure.renderable": component("azure.renderable", visible=False),
        "azure.transform": component("azure.transform", translation=[4.34, 0, 0]),
    }})
    return """
local inspection_init, inspection_update = init, update
""" + WEATHER_SCRIPT.read_text(encoding="utf-8") + """
local weather_init, weather_update = init, update

function init()
    inspection_init()
    weather_init()
end

function update(delta)
    inspection_update(delta)
    weather_update(delta)
end
"""


def install(project, chair_id, window_id, pose_report=None, *, weather=False):
    project = project.resolve(strict=True)
    root = project.parent
    descriptor = read_json(project)
    if weather and pose_report is not None:
        raise ValueError("Choose one room study")
    if weather:
        variant_name, suffix, label = WEATHER_VARIANT, "-weather-study", " - Room weather study"
    elif pose_report is not None:
        variant_name, suffix, label = POSE_VARIANT, "-pose-study", " - Room pose study"
    else:
        variant_name, suffix, label = VARIANT, "-inspection", " - Room inspection"
    variant = root / f"{variant_name}.azureproject"
    extension = root / variant_name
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
    render_nodes = {MARKER, FIGURE}
    if weather:
        render_nodes.add(RAIN)
    if (render_nodes | {CLOCK}).intersection(nodes) or any(asset["id"] in render_nodes for asset in room["resources"]):
        raise ValueError("The room already uses an inspection node or resource ID")
    cameras = [node["id"] for node in room["nodes"] if "azure.camera" in node["components"]
               and node["components"]["azure.camera"]["data"].get("enabled", True)]
    if len(cameras) != 1:
        raise ValueError("Expected one active room camera for the inspection marker")

    bindings = descriptor["runtime"]["input"]
    used_keys = {key for keys in bindings.values() for key in keys}
    controls = dict(CONTROL_KEYS)
    if pose_report is not None:
        controls[POSE_PAUSE] = [85]
    if weather:
        controls[WEATHER_INPUT] = [70]
    if any(action in bindings or used_keys.intersection(keys) for action, keys in controls.items()):
        raise ValueError("The requested inspection keys must be available")
    bindings.update(controls)
    descriptor["mounts"].append({"name": MOUNT, "path": variant_name})
    descriptor["startupScene"] = reference("boot.azurelevel")
    descriptor["id"] += suffix
    descriptor["name"] += label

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
    if pose_report is not None:
        driver += add_pose_study(room, cameras[0], pose_report)
    if weather:
        driver += add_weather_study(room, window_id)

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
    if pose_report is not None:
        files[extension / "figure.json"] = {"schemaVersion": 1, "initial": "idle",
                                            "states": [{"name": "idle", "clip": 0}], "transitions": []}
    if weather:
        files[extension / "window-rain.gltf"] = rain_asset()
        files[extension / "weather.json"] = {"schemaVersion": 1, "initial": "rain", "transitions": [],
                                             "states": [{"name": "rain", "clip": 0, "loop": True}]}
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
    study = parser.add_mutually_exclusive_group()
    study.add_argument("--pose-rig-report", type=Path)
    study.add_argument("--rain-study", action="store_true")
    args = parser.parse_args()
    pose_report = read_json(args.pose_rig_report) if args.pose_rig_report else None
    print(install(args.project, args.chair, args.window, pose_report, weather=args.rain_study))
