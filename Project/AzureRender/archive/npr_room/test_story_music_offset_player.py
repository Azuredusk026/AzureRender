"""Replay a configured story cue and its replacement through the Windows Player."""

import argparse
import json
import os
from pathlib import Path
import shutil
import sys

from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_chapters import lua_value

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_notes_player import playing
from test_original_music_player import fixture, write

SCRIPT = """
local music, voice, bgm
local track = {"Direction cue", ".6", "123", "25"}

function init()
    voice, bgm = self:find("opening-story-music"), self:find("room-music")
    music = new_story_music(self, {["Direction cue"] = stagedDirectionCue})
    music:begin({musicLoop = false})
end

function update(dt)
    if self:pressed("story-play") then assert(music:play(track)) end
    if self:pressed("story-replace") then
        assert(music:play({"Direction cue", ".6", "0", "5"}))
    end
    if self:pressed("story-finish") then music:finish() end
    music:update(dt)
    if self:pressed("story-probe") then
        assert(self:try_write_save("cue-observation", {bgm:audio_playing(),
            bgm:audio_position(), voice:audio_playing(), voice:audio_position(),
            voice:get("azure.audio-source", "volume"), voice:get("azure.audio-source", "loop")}))
    end
end
"""

def stage(output, cue):
    example = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
    project = fixture(output, example / "music.lua")
    assets = project.parent / "assets"
    filename = "direction-cue" + cue.suffix
    shutil.copyfile(cue, assets / filename)
    source = "local stagedDirectionCue = " + lua_value("assets:/" + filename) + "\n"
    source += (example / "story-music.lua").read_text(encoding="utf-8") + SCRIPT
    (assets / "story.lua").write_text(source, encoding="utf-8")
    actions = {"story-play": "Start", "story-replace": "Restart", "story-finish": "Finish",
               "story-probe": "Inspect"}
    buttons = "".join(f'<button id="{key}" data-action="{key}">{label}</button>'
                      for key, label in actions.items())
    document = ('<rml><head><style>body {font-family:LatoLatin;color:white;padding:24dp;}'
                'button {margin:4dp;padding:8dp;background-color:#406677;}</style></head>'
                '<body>' + buttons + '</body></rml>')
    (assets / "story.rml").write_text(document, encoding="utf-8")
    descriptor = json.loads(project.read_bytes())
    descriptor["runtime"]["input"] = {key: [] for key in actions}
    write(project, descriptor)
    level = assets / "room.azurelevel"
    data = json.loads(level.read_bytes())
    components = data["nodes"][0]["components"]
    components.pop("azure.audio-source")
    components["azure.script"]["data"]["asset"] = "assets:/story.lua"
    components["azure.game-ui"]["data"]["asset"] = "assets:/story.rml"
    for node, props in (
            ("room-music", {"asset": "assets:/tone-2.wav", "autoplay": True, "loop": True, "volume": .2}),
            ("opening-story-music", {"asset": "", "volume": 0})):
        data["nodes"].append({"id": node, "components": {"azure.audio-source": {
            "type": "azure.audio-source", "version": 1, "data": props}}})
    write(level, data)
    return project

def verify(player, resources, cue, output):
    output.mkdir()
    project = stage(output / "project", cue)
    profile, controller = output / "profile", {}
    with playing(player, project, resources, profile, output / "replay", 3,
                 on_ready=lambda _, call: controller.update(call=call),
                 player_args=("--fixed-frame-step", "--capture-fps", "12")) as (click, *_):
        def probe():
            click("story-probe")
            path, = profile.glob("project-*/save-cue-observation.json")
            return json.loads(path.read_bytes())["payload"]

        click("story-play")
        controller["call"]("wait-frames", frames=24)
        first = probe()
        assert first[0] is False and first[2] is True, first
        assert 123 <= first[3] < 129 and 0 < first[4] < .6 and first[5] is False, first
        click("story-replace")
        controller["call"]("wait-frames", frames=40)
        second = probe()
        assert second[0] is False and second[2] is True, second
        assert 0 < second[3] < 7 and 0 < second[4] < .6 and second[5] is False, second
        assert second[1] == first[1], (first, second)
        click("story-finish")
        controller["call"]("wait-frames", frames=30)
        finished = probe()
        assert finished[0] is True and finished[1] != second[1] and finished[2] is False, finished
    result = dict(cueSHA256=digest(cue), first=first, restarted=second, finished=finished, cleanExit=True)
    write(output / "verification.json", result)
    return result

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "cue", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(args.resources.resolve())
    print(json.dumps(verify(args.player.resolve(), args.resources.resolve(), args.cue.resolve(), args.output.resolve())))
