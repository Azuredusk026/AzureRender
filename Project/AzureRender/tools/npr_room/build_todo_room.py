"""Add the task-list controller to a prepared room project."""

import argparse
import json
import os
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import TODO_ACTIONS, activate_room_control, install_todo_audio, ui_font_document


CONTROLLER = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/todo.lua"


def refresh_controller(room):
    project = json.loads((room / "project.azureproject").read_bytes())
    mounts = [mount["path"] for mount in project["mounts"] if mount["name"] == "assets"]
    if mounts != ["assets"]:
        raise ValueError("The task controller requires the room assets mount")
    actions = project["runtime"]["input"]
    if any(f"todo-{name}" not in actions for name in TODO_ACTIONS):
        raise ValueError("The room is missing task list actions")
    assets = room / "assets"
    level = json.loads((assets / "room.azurelevel").read_bytes())
    nodes = [node for node in level["nodes"] if node["id"] == "room-todo"]
    if len(nodes) != 1 or nodes[0]["components"]["azure.script"]["data"]["asset"] != "assets:/todo.lua":
        raise ValueError("The room is missing its task list controller binding")

    target = assets / CONTROLLER.name
    metadata = target.with_suffix(".lua.azmeta")
    resource_id = json.loads(metadata.read_bytes())["id"]
    before, after = digest(target), digest(CONTROLLER)
    if before != after:
        with tempfile.TemporaryDirectory(prefix="todo-refresh-", dir=assets) as folder:
            staged = Path(folder) / target.name
            shutil.copyfile(CONTROLLER, staged)
            os.replace(staged, target)
    return {"controller": "assets:/todo.lua", "resourceId": resource_id,
            "previousSHA256": before, "controllerSHA256": after}


def stage_todo(room, output, source, playback):
    descriptor = json.loads((room / "project.azureproject").read_bytes())

    def copy_asset(path, destination):
        return os.link(path, destination) if Path(path).suffix.lower() == ".glb" else shutil.copyfile(path, destination)

    with tempfile.TemporaryDirectory(prefix="room-todo-", dir=output.parent) as parent:
        project = Path(parent) / "project"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_asset, ignore=shutil.ignore_patterns(".azure"))
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        activate_room_control(descriptor, level, "todo", TODO_ACTIONS)
        install_todo_audio(source, playback, assets, level)
        write(project / "project.azureproject", descriptor)
        write(level_path, level)
        shutil.copyfile(CONTROLLER, assets / CONTROLLER.name)
        rml = (CONTROLLER.parent / "timer.rml").read_text(encoding="utf-8")
        fonts = sorted(path.name for path in assets.glob("ui-fallback.*") if path.suffix.lower() in (".otf", ".ttf"))
        if fonts:
            font, = fonts
            rml = ui_font_document(rml, font)
        (assets / "timer.rml").write_text(rml, encoding="utf-8", newline="\n")
        publish_directory(project, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--room", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--output", type=Path)
    mode.add_argument("--refresh-controller", action="store_true")
    parser.add_argument("--source", type=Path)
    parser.add_argument("--audio-playback", type=Path)
    args = parser.parse_args()
    if args.refresh_controller:
        if args.source is not None or args.audio_playback is not None:
            parser.error("--refresh-controller uses the room's existing media")
        print(json.dumps(refresh_controller(args.room)))
    else:
        if args.source is None or args.audio_playback is None:
            parser.error("--output requires --source and --audio-playback")
        stage_todo(args.room, args.output, args.source, args.audio_playback)


if __name__ == "__main__":
    main()
