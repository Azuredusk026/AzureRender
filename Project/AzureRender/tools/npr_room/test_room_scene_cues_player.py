"""Replay screen sharing, scene sounds and chapter recovery through the room Player."""

import argparse
import json
import math
from pathlib import Path
import shutil
import struct
import sys
import time
import wave

from PIL import Image

from tools.npr_room.build_story_room import scene_cue_markup, scene_sound_sources
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import room_copy
from tools.npr_room.story_chapters import lua_value

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_audio_gain import process_image, query_state, write_json
from test_notes_player import playing
from test_story_player import assert_locked, slot, wait_for_slot


KEYS = {"scene-cue-switch": 49, "scene-cue-probe": 50}
SECOND_ROOM = "assets:/cue-second.azurelevel"
PLAY = {"command": "ScreenSharing_1_Play"}
END = {"command": "ScreenSharing_1_End"}
SOUND = {"command": "PlaySE", "soundAsset": "scene-cue.wav", "delaySeconds": .2}


def script(chapters):
    return """
local chapters = """ + lua_value(chapters) + """
local player
local frame = 0
function init()
    player = new_story_room(self, chapters, {}, {en = .014}, {},
        function() return "en" end, function() return 1 end)
end
function update(dt)
    player:update(dt, true, false)
    frame = frame + 1
    if self:pressed("scene-cue-switch") then self:load_level("assets:/cue-second.azurelevel") end
    if self:pressed("scene-cue-probe") then
        local a = assert(self:find("story-se-1"))
        local b = assert(self:find("story-se-2"))
        assert(self:try_write_save("scene-cue-probe", {frame,
            a:get("azure.audio-source", "asset"), b:get("azure.audio-source", "asset"),
            a:audio_playing(), b:audio_playing()}))
    end
end
"""


def stage(room, output):
    def wait(seconds):
        return {"command": "WaitForSeconds", "seconds": seconds}

    with room_copy(room, output) as project:
        assets = project / "assets"
        rate, frames = 16000, 26400
        with wave.open(str(assets / SOUND["soundAsset"]), "wb") as wav:
            wav.setparams((1, 2, rate, 0, "NONE", "not compressed"))
            samples = (int(1800 * math.sin(2 * math.pi * 352 * i / rate)) for i in range(frames))
            wav.writeframes(struct.pack(f"<{frames}h", *samples))
        timing = {"frames": frames, "sampleRate": rate}
        chapters = [{"group": "community-scene-cue", "episode": 1, "unlockLevel": 0,
                     "title": {"en": "Community preview"},
                     "commands": [PLAY, dict(SOUND, **timing, row=1, loop=False, stopSeconds=-1),
                                  wait(2.35), END, wait(1.45), {"command": "EndScenario"}]},
                    {"group": "community-stage-cue", "episode": 2, "unlockLevel": 0,
                     "title": {"en": "Stage cue"},
                     "commands": [PLAY, dict(SOUND, **timing, row=2, loop=True, stopSeconds=.45),
                                  wait(1.6), END, wait(1.4), {"command": "EndScenario"}]}]
        descriptor = project / "project.azureproject"
        config = json.loads(descriptor.read_bytes())
        inputs = config["runtime"]["input"]
        assert not any(set(KEYS.values()).intersection(keys) for keys in inputs.values())
        inputs.update({action: [key] for action, key in KEYS.items()})
        inputs["opening-story-replay-2"] = []
        write_json(descriptor, config)
        settings = assets / "room-story.azlualibs"
        libraries = json.loads(settings.read_bytes())
        libraries["libraries"].extend(f"assets:/{name}.lua"
                                      for name in ("story-music", "story-noise", "story-scene-cues", "story-room"))
        write_json(settings, libraries)
        doc = assets / "timer.rml"
        content = scene_cue_markup(doc.read_text(encoding="utf-8"), chapters)
        replay_row = next(line for line in content.splitlines() if 'id="opening-story-replay-1"' in line)
        content = content.replace(replay_row, replay_row + "\n" + replay_row.replace("replay-1", "replay-2"))
        doc.write_text(content.replace("</body>", '<div id="opening-story-input-mask"></div></body>'),
                       encoding="utf-8")
        level_path = assets / "room.azurelevel"
        level = json.loads(level_path.read_bytes())
        bindings = [("opening-story-music", "azure.audio-source", {}),
                    ("opening-story-noise", "azure.screen-noise", {}), *scene_sound_sources(chapters)]
        level["nodes"].extend({"id": name, "components": {
            kind: {"type": kind, "version": 1, "data": data}}} for name, kind, data in bindings)
        write_json(level_path, level)
        level["id"] = "cue-second"
        write_json(assets / "cue-second.azurelevel", level)
        (assets / "room-story.lua").write_text(script(chapters), encoding="utf-8")
    return output / "project.azureproject", [chapter["group"] for chapter in chapters]


def sharing_pixels(path):
    with Image.open(path) as image:
        width, height = image.size
        region = image.crop((int(width * .72), int(height * .12), int(width * .95), int(height * .31)))
        rgb = region.convert("RGB").tobytes()
        return sum(rgb[i + 1] > 130 and rgb[i + 1] > rgb[i] + 45 and rgb[i + 2] > rgb[i] + 35
                   for i in range(0, len(rgb), 3))


def replay(player, room, resources, warm_cache, output):
    output.mkdir()
    project, groups = stage(room, output / "room")
    cache = project.parent / ".azure/cache/vulkan" / warm_cache.name
    cache.parent.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache)
    profile = output / "profile"
    control = {}
    pids = []

    def ready(window, call):
        assert process_image(window.pid).samefile(player)
        control["call"] = call
        call("input", domain="game", event={"action": "focus", "focused": True})
        pids.append(window.pid)

    def probe(press):
        previous = slot(profile, "scene-cue-probe")
        press(KEYS["scene-cue-probe"], "game")
        return wait_for_slot(profile, "scene-cue-probe", lambda row: previous is None or row[0] != previous[0], 4)[1:]

    with playing(player, project, resources, profile, output / "switch", on_ready=ready) as (click, press, _, capture):
        before = sharing_pixels(capture("room.png"))
        click("opening-story-start")
        time.sleep(.65)
        visible = sharing_pixels(capture("sharing.png"))
        assert visible > before + 100, (before, visible)
        assert query_state(control["call"])["audioStarts"] == 1
        assert probe(press) == ["assets:/scene-cue.wav", "", True, False]
        press(KEYS["scene-cue-switch"], "game")
        deadline = time.monotonic() + 10
        while query_state(control["call"])["levelReference"] != SECOND_ROOM:
            assert time.monotonic() < deadline, "The independent room did not become ready"
            time.sleep(.05)
        assert probe(press) == ["", "", False, False]
        assert query_state(control["call"])["audioStarts"] <= 1
        assert slot(profile, "room-unlocks") is None
        after_switch = sharing_pixels(capture("after-switch.png"))
        assert after_switch <= before + 100, (before, after_switch)

    with playing(player, project, resources, profile, output / "complete", 2, on_ready=ready) as (click, press, _, capture):
        for index in (1, 2):
            click("opening-story-start", wait=5)
            wait_for_slot(profile, "room-unlocks", lambda value: value[1] == groups[:index], 12)
            assert probe(press) == ["", "", False, False]
        click("notes-toggle", wait=6)
        click("notes-toggle")
        after_complete = sharing_pixels(capture("after-complete.png"))
        assert after_complete <= before + 100, (before, after_complete)
    with playing(player, project, resources, profile, output / "cold", 0, on_ready=ready) as (click, *_):
        saved = slot(profile, "room-unlocks")
        assert saved[1] == groups
        assert_locked(click)
        click("opening-story-log", wait=6)
        click("opening-story-log")
    assert len(set(pids)) == 3
    result = {"playerSHA256": digest(player), "sharingPixels": [before, visible, after_switch, after_complete],
              "sceneSwitchCancelledChapter": True, "startedSceneSounds": 3, "releasedSourcePairs": 3,
              "coldChapterProgress": saved, "cleanExits": 3}
    write_json(output / "verification.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    keys = ("player", "room", "resources", "warm-cache", "output")
    for key in keys:
        parser.add_argument("--" + key, type=Path, required=True)
    arguments = parser.parse_args()
    print(json.dumps(replay(*(getattr(arguments, key.replace("-", "_")).resolve() for key in keys))))
