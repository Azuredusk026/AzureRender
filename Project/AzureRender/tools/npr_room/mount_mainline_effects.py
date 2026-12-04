"""Mount the source-locked presentation in a writable formal-room layer."""

import json
import os
from pathlib import Path

from tools.npr_room import opening_blackout, opening_camera, opening_chromatic, opening_glitch_room, opening_screen_move
from tools.npr_room.build_music_room import normalize_music_page
from tools.npr_room.build_story_room import EXAMPLE
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once, update_ui_receipts
from tools.npr_room.story_chapters import lua_value


def mount_effects(room, source):
    room, source = room.resolve(), source.resolve()
    assert not room.is_relative_to(source), "The original room is a read-only input"
    normalize_music_page(room)
    assets = room / "assets"
    level_path = assets / "room.azurelevel"
    program_path = assets / "pomodoro.lua"
    assert level_path.stat().st_nlink == program_path.stat().st_nlink == 1
    effects_source = source / "windows-opening-reference"
    lock = effects_source / "windows-opening-effects-source-lock.json"
    image_catalog = source / "image-catalog"
    packs = [module.room_inputs(lock, image_catalog)
             for module in (opening_blackout, opening_chromatic, opening_screen_move)]
    packs.append(opening_glitch_room.room_inputs(
        lock, image_catalog, effects_source / "glitch-validation/glitch-camera-source.json",
    ))
    level = json.loads(level_path.read_bytes())
    level_digest, script_digest = digest(level_path), digest(program_path)
    ids = {node["id"] for node in level["nodes"]}
    for node, media, _ in packs:
        assert node["id"] not in ids
        level["nodes"].append(node)
        for filename, original in media.items():
            assert original.resolve().is_relative_to(source)
            os.link(original, assets / filename)
    camera_path = (source / "story-motion-reference/tutorial-camera/windows-camera/opening-camera-unity-trace.json")
    camera_trace = json.loads(camera_path.read_bytes())
    camera_track = opening_camera.compile_track(level, camera_trace)
    needle = "local function new_room_opening(roomLanguage, level)"
    program = program_path.read_text(encoding="utf-8")
    runtime_effects = "\n\n".join((EXAMPLE / item).read_text(encoding="utf-8").rstrip()
                                  for item in ("story-blackout.lua", "story-glitch.lua", "story-camera.lua"))
    mounts = Path(__file__).resolve().with_name("mainline_presentation_bindings.lua").read_text(encoding="utf-8")
    source_bindings = f"local mounted_mainline_camera = {lua_value(camera_track)}"
    program = replace_once(program, needle, "\n\n".join((runtime_effects, mounts, source_bindings, needle)))
    program = replace_once(program, 'function() return roomLanguage:text(opening_tags) end, level)',
                           'function() return roomLanguage:text(opening_tags) end, level, nil, nil, nil, '
                           'new_story_camera(self, mounted_mainline_camera), nil, mounted_mainline_effects(self))')
    write(level_path, level)
    program_path.write_text(program, encoding="utf-8", newline="\n")
    update_ui_receipts(room, levelSHA256=(level_digest, digest(level_path)),
                       scriptSHA256=(script_digest, digest(program_path)))
    write(room / "mainline-presentation-receipt.json", {
        "schemaVersion": 1, "sourceLockSHA256": digest(lock), "originalLevelSHA256": level_digest,
        "originalScriptSHA256": script_digest, "levelSHA256": digest(level_path), "scriptSHA256": digest(program_path),
        "effects": [receipt for _, _, receipt in packs], "cameraSHA256": digest(camera_path),
    })
