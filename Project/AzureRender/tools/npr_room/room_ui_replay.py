"""Compile a named Room interaction route for the standard Player replay reader."""

import argparse
import json
import math
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.room_dashboard import ASSETS
from tools.npr_room.room_ui_project import room_copy


ROUTES = ASSETS.parent / "tests/room-ui-routes.json"


def compile_replay(inputs, timeline, fps):
    """Use existing keys first. Bind UI-only actions in the replay project."""
    if not isinstance(fps, int) or not 1 <= fps <= 240:
        raise ValueError("Invalid simulation rate")
    used = {key for keys in inputs.values() for key in keys}
    free = iter(key for key in (*range(300, 315), *range(320, 337), *range(48, 58)) if key not in used)
    bindings = dict(inputs)
    events = [
        {"frame": 0, "action": "focus", "focused": True},
        {"frame": 0, "action": "wait-level", "reference": "assets:/room.azurelevel", "timeoutFrames": 1800},
    ]
    for seconds, action in timeline:
        if action not in bindings or not math.isfinite(seconds) or seconds < 0:
            raise ValueError(f"Invalid replay action {action}")
        frame = round(seconds * fps)
        if frame <= events[-1]["frame"]:
            raise ValueError(f"Overlapping replay action {action}")
        if not bindings[action]:
            key = next(free, None)
            if key is None:
                raise ValueError("No free keys for this route")
            bindings[action] = [key]
        key = bindings[action][0]
        if any(key in values for name, values in bindings.items() if name != action):
            raise ValueError(f"Ambiguous binding for {action}")
        for offset, down in enumerate((True, False)):
            events.append({"frame": frame + offset, "action": "key", "key": key, "down": down})
    return bindings, {"schemaVersion": 1, "actions": events}


def stage(room, output, route):
    manifest = json.loads(ROUTES.read_bytes())
    if manifest["schemaVersion"] != 1:
        raise ValueError("Unsupported replay schema")
    config = json.loads((room / "project.azureproject").read_bytes())
    inputs, replay = compile_replay(config["runtime"]["input"], manifest["routes"][route], manifest["fps"])
    config["runtime"]["input"] = inputs
    with room_copy(room, output) as project:
        write(project / "project.azureproject", config)
        write(project / "actions.json", replay)
    return manifest["fps"]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("room", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("route")
    args = parser.parse_args()
    print(stage(args.room, args.output, args.route))
