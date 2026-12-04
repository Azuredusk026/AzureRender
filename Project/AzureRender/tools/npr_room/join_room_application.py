"""Join the formal application and authored room in an independently writable room."""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import shutil

from tools.npr_room.build_music_room import normalize_music_page
from tools.npr_room.build_story_room import EXAMPLE
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.story_chapters import lua_value


_NUMBER_OR_BOOLEAN = r"(?:true|false|[+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[Ee][+-]?\d+)?)"
_FACE_DATA = re.compile(
    r'"(?:\\.|[^"\\])*"|(?P<array>\{' + _NUMBER_OR_BOOLEAN + r"(?:," + _NUMBER_OR_BOOLEAN + r"){3,}\})"
)
_FACE_REFERENCE = re.compile(r"roomFaceArrays\[(\d+)\]")
_APP_NODES = ("opening-story-", "room-music-source-", "story-ambient-", "story-se-")


def json_file(path):
    return json.loads(path.read_bytes())


def compact_face(expression):
    """Share equal immutable Lua arrays while preserving every original literal."""
    assert not _FACE_REFERENCE.search(expression)
    arrays = Counter(match["array"] for match in _FACE_DATA.finditer(expression) if match["array"])
    shared = [literal for literal, count in arrays.items()
              if (count - 1) * len(literal) > count * (len("roomFaceArrays[]") + 4)]
    indices = {literal: index for index, literal in enumerate(shared, 1)}
    compact = _FACE_DATA.sub(lambda m: f"roomFaceArrays[{indices[m['array']]}]"
                             if m["array"] in indices else m[0], expression)
    table = "local roomFaceArrays = {\n" + ",\n".join(shared) + "\n}\n"
    assert _FACE_REFERENCE.sub(lambda m: shared[int(m[1]) - 1], compact) == expression
    return table, compact


def assign(source, name):
    matches = re.findall(r"^local " + name + r" = (.+)$", source, re.MULTILINE)
    assert len(matches) == 1, name
    return matches[0]


def refresh_work_reward(script):
    progression = (EXAMPLE / "work-progression.lua").read_text(encoding="utf-8").rstrip()
    if progression in script:
        return script
    previous_rounding = replace_once(progression, "math.floor(linearReward(seconds, config.points) + 1e-7)",
                                     "math.floor(linearReward(seconds, config.points))")
    return replace_once(script, previous_rounding, progression)


def join_story(world, app, chapters):
    face_source = assign(world, "story_face_tracks")
    shared, face = compact_face(face_source)
    body = assign(world, "story_body_states")
    available = set(map(int, re.findall(r'\["(\d+)"\]', body)))
    body_chapters = {chapter["group"]: True for chapter in chapters
                     if all(row.get("bodyMotion", -1) in available | {-1} for row in chapter["commands"])}
    modules = ("story-book-layout.lua", "story-body.lua", "story-desk.lua", "story-face.lua")
    data = "\n".join("local " + name + " = " + assign(world, name)
                     for name in ("story_book_layouts", "story_body_states", "story_desk_poses"))
    body_config = "local joinedBodyChapters = " + lua_value(body_chapters)
    binding = Path(__file__).resolve().with_name("joined_room_story_body.lua").read_text(encoding="utf-8")
    content = "\n\n".join([shared + "local story_face_tracks = " + face, data, body_config,
                           *(EXAMPLE.joinpath(name).read_text(encoding="utf-8") for name in modules), binding])
    app = refresh_work_reward(app)
    opener = "local function new_room_opening(roomLanguage, level)"
    app = replace_once(app, opener, content + "\n\n" + opener.replace("level)", "level, setMotion)"))
    app = replace_once(app, 'end, level, nil, nil, nil, new_story_camera(self, mounted_mainline_camera), nil,',
                       'end, level, new_story_book_layout(self, story_book_layouts, "Book_1", "later_01", 1), '
                       'new_joined_story_body(setMotion), new_story_desk(self, story_desk_poses), '
                       'new_story_camera(self, mounted_mainline_camera), new_story_face(self, story_face_tracks),')
    entry = ('        roomOpening = new_room_opening(roomLanguage, function()\n'
             '            local progress = workCalendar and workCalendar:progress()\n'
             '            return progress and progress[1] or 1\n'
             '        end)')
    app = replace_once(app, entry, entry[:-1] + ", setHeroineState)")
    size = len(app.encode("utf-8"))
    assert size < 1024 * 1024, size
    return app, {"encodedBytes": size, "authoredFaceBytes": len(face_source.encode()),
                 "sharedFaceBytes": len((shared + face).encode()), "fullStoryBodyBindings": sorted(body_chapters)}


def ambient_markup(document):
    start = document.index('<button id="ambient-toggle"')
    end = document.index('<button id="room-voice-talk"', start)
    return document[start:end]


def overlay_assets(source, target):
    folders = ("voice", "music", "ambient", "story-music", "story-se")
    files = {"music.lua", "music.lua.azmeta"}
    files.update(path.name for path in source.glob("opening-*.png*"))
    files.update(path.name for path in source.glob("story-*.png*"))
    for relative in sorted(files):
        original, destination = source / relative, target / relative
        if original.is_file():
            if destination.exists():
                if original.samefile(destination):
                    continue
                if destination.suffix.lower() == ".png":
                    if digest(original) != digest(destination):
                        pending = destination.with_name(destination.name + ".new")
                        copy_room_asset(original, pending)
                        pending.replace(destination)
                    continue
                assert destination.stat().st_nlink == 1
                shutil.copyfile(original, destination)
            else:
                copy_room_asset(original, destination)
    for name in folders:
        directory = source / name
        if not directory.is_dir():
            continue
        for original in directory.iterdir():
            if not original.is_file():
                continue
            destination = target / name / original.name
            if destination.exists():
                if not original.samefile(destination):
                    assert digest(original) == digest(destination), destination
                continue
            destination.parent.mkdir(exist_ok=True)
            copy_room_asset(original, destination)


def join_room(world, application, chapters_path, output):
    world, application = world.resolve(), application.resolve()
    assert not output.exists()
    app_assets = application / "assets"
    app_project = json_file(application / "project.azureproject")
    world_project = json_file(world / "project.azureproject")
    assert app_project["id"] == world_project["id"] and app_project["startupScene"] == world_project["startupScene"]
    chapters = json_file(chapters_path)["chapters"]
    with room_copy(world, output) as joined:
        target = joined / "assets"
        shutil.copyfile(world / "window-catalog-assembly.json", joined / "window-catalog-assembly.json")
        overlay_assets(app_assets, target)
        descriptor = json_file(joined / "project.azureproject")
        inputs = descriptor["runtime"]["input"]
        for name, bindings in app_project["runtime"]["input"].items():
            if name in inputs:
                assert not inputs[name] or not bindings or inputs[name] == bindings, name
            if name not in inputs or not inputs[name]:
                inputs[name] = bindings
        write(joined / "project.azureproject", descriptor)

        level_path = target / "room.azurelevel"
        world_level = json_file(level_path)
        nodes = {node["id"]: node for node in world_level["nodes"]}
        app_level = json_file(app_assets / "room.azurelevel")
        for node in app_level["nodes"]:
            name = node["id"]
            if name in ("room-music", "opening-story-noise"):
                assert name in nodes
                nodes[name]["components"] = node["components"]
            elif name.startswith(_APP_NODES):
                if name in nodes:
                    assert node == nodes[name], name
                else:
                    world_level["nodes"].append(node)
                    nodes[name] = node
        write(level_path, world_level)

        document = target / "timer.rml"
        app_markup = (app_assets / "timer.rml").read_text(encoding="utf-8")
        document.write_text(replace_once(app_markup, ambient_markup(app_markup),
                                         ambient_markup(document.read_text(encoding="utf-8"))),
                            encoding="utf-8", newline="\n")
        normalize_music_page(joined)
        script_path = target / "pomodoro.lua"
        joined_story, story = join_story(script_path.read_text(encoding="utf-8"),
                                       (app_assets / "pomodoro.lua").read_text(encoding="utf-8"), chapters)
        script_path.write_text(joined_story, encoding="utf-8", newline="\n")
        for name in ("music-receipt.json", "opening-story-room-receipt.json", "mainline-presentation-receipt.json"):
            shutil.copyfile(application / name, joined / name)
        app_receipt = json_file(application / "opening-story-room-receipt.json")
        update_ui_receipts(joined, levelSHA256=(app_receipt["levelSHA256"], digest(level_path)),
                           scriptSHA256=(app_receipt["scriptSHA256"], digest(script_path)),
                           documentSHA256=(app_receipt["documentSHA256"], digest(document)))
        write(joined / "joint-room-assembly.json", {
            "schemaVersion": 1, "story": story, "chaptersSHA256": digest(chapters_path),
            "legacyProfileId": descriptor["id"], "levelSHA256": digest(level_path),
            "documentSHA256": digest(document), "scriptSHA256": digest(script_path),
        })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("world", "application", "chapters", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    join_room(args.world, args.application, args.chapters, args.output)
