"""Exercise the room ending through Player input, cancellation and cold reopen."""

import argparse
import json
from pathlib import Path
import shutil
import sys
import time

from PIL import Image, ImageStat

from tools.npr_room.build_story_room import ending_markup
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy
from tools.npr_room.story_chapters import lua_value

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import process_image, write_json
from test_notes_player import playing
from test_story_player import assert_locked, slot, wait_for_slot


CHAPTER = {
    "group": "community-ending", "episode": 1, "unlockLevel": 0,
    "title": {"en": "Community project"},
    "commands": [
        {"command": "PlayBGM", "arguments": ["Closing theme", ".65", "0", ".1"]},
        {"command": "BlackFadeOut", "row": 1, "seconds": .4},
        {"command": "StartEndCredits"},
        {"command": "ChangeVolumeBGM", "track": "Closing theme", "gain": 0, "seconds": .25},
        {"command": "FinishEndCredits"},
        {"command": "EndScenario"},
    ],
}
CREDITS = {"cards": ["Project design", "Community playtesters"],
           "fadeIn": .15, "hold": 1.5, "fadeOut": .15, "gap": .2}


def stage(room, output):
    with room_copy(room, output) as project:
        assets = project / "assets"
        settings = assets / "room-story.azlualibs"
        libraries = json.loads(settings.read_bytes())
        libraries["libraries"].extend(f"assets:/{name}.lua"
                                      for name in ("story-music", "story-noise", "story-ending", "story-room"))
        write_json(settings, libraries)
        document = assets / "timer.rml"
        markup = ending_markup(document.read_text(encoding="utf-8"), [CHAPTER], CREDITS)
        document.write_text(markup.replace("</body>", '<div id="opening-story-input-mask"></div></body>'),
                            encoding="utf-8")
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        for name, kind in (("music", "azure.audio-source"), ("noise", "azure.screen-noise")):
            level["nodes"].append({"id": "opening-story-" + name, "components": {
                kind: {"type": kind, "version": 1, "data": {}},
            }})
        write_json(level_path, level)
        program = f"""
local chapter = {lua_value(CHAPTER)}
opening_end_credits = {lua_value(CREDITS)}
local player
function init()
    player = new_story_room(self, {{chapter}}, {{["Closing theme"] = "assets:/music/original-room-01.wav"}},
        {{en = .014}}, {{}}, function() return "en" end, function() return 1 end)
end
function update(dt) player:update(dt, true, false) end
"""
        (assets / "room-story.lua").write_text(program, encoding="utf-8")
    return output / "project.azureproject"


def center_light(path):
    with Image.open(path) as source:
        width, height = source.size
        area = source.crop((width // 5, height // 4, width * 4 // 5, height * 3 // 4)).convert("L")
        return ImageStat.Stat(area).mean[0], sum(area.histogram()[200:])


def replay(player, room, resources, warm_cache, output):
    output.mkdir()
    project = stage(room, output / "room")
    cache = project.parent / ".azure/cache/vulkan" / warm_cache.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache)
    profile = output / "profile"
    pids = []

    def ready(window, _):
        assert process_image(window.pid).samefile(player)
        pids.append(window.pid)

    with playing(player, project, resources, profile, output / "interrupted", 1,
                 on_ready=ready) as (click, _, _, screenshot):
        before, _ = center_light(screenshot("before.png"))
        click("opening-story-start")
        time.sleep(.7)
        during, bright = center_light(screenshot("credits.png"))
        assert before > 5 and during < before * .35 and bright > 20, (before, during, bright)
        assert slot(profile, "room-unlocks") is None
    assert slot(profile, "room-unlocks") is None

    with playing(player, project, resources, profile, output / "complete", 1,
                 on_ready=ready) as (click, *_):
        click("opening-story-start")
        completed = wait_for_slot(profile, "room-unlocks", lambda value: value[1] == [CHAPTER["group"]], 12)
        click("opening-story-log", wait=6)
        click("opening-story-log")
        click("notes-toggle", wait=6)
        click("notes-toggle")
    with playing(player, project, resources, profile, output / "cold", 0,
                 on_ready=ready) as (click, *_):
        assert slot(profile, "room-unlocks") == completed
        assert_locked(click)
        click("opening-story-log", wait=6)
        click("opening-story-log")
    assert len(set(pids)) == 3
    result = {"playerSHA256": digest(player), "roomLuminance": before, "creditsLuminance": during,
              "brightCreditPixels": bright,
              "interruptedWithoutSave": True, "coldChapterProgress": completed, "cleanExits": 3}
    write_json(output / "verification.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    keys = ("player", "room", "resources", "warm-cache", "output")
    for key in keys:
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(replay(*(getattr(args, key.replace("-", "_")).resolve() for key in keys))))
