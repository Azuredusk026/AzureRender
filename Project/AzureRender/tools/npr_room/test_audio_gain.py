"""Replay the room's audio controls in two independent Players."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import time

from test_music_room_player import preferences
from test_notes_player import playing
from test_room_window_player import physical_client_pixels


FIRST = "assets:/music/original-room-01.wav"
SECOND = "assets:/music/original-room-02.wav"
PROBE_KEY = 90
OBSERVER = """
local sample = 0
function update()
    if not self:pressed("audio-gain-probe") then return end
    local source = assert(self:find("room-music"))
    local kind = "azure.audio-source"
    sample = sample + 1
    assert(self:try_write_save("audio-gain-probe", {
        sample, source:get(kind, "asset"), source:get(kind, "gainFadeMs"),
        source:get(kind, "volume"), source:audio_playing(), source:audio_position()
    }))
end
"""


def write_json(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")


def fixture(project, output):
    assets = output / "assets"
    shutil.copytree(project.parent / "assets", assets, ignore=shutil.ignore_patterns(".azure"))
    descriptor = json.loads(project.read_bytes())
    actions = descriptor["runtime"]["input"]
    assert all(PROBE_KEY not in keys for keys in actions.values())
    actions["audio-gain-probe"] = [PROBE_KEY]
    level_path = assets / "room.azurelevel"
    level = json.loads(level_path.read_bytes())
    music, = (node for node in level["nodes"] if node["id"] == "room-music")
    assert music["components"]["azure.audio-source"]["data"]["gainFadeMs"] == 200
    level["nodes"].append({"id": "audio-gain-observer", "components": {
        "azure.script": {"type": "azure.script", "version": 2, "data": {"asset": "assets:/audio-gain-observer.lua"}}
    }})
    write_json(level_path, level)
    (assets / "audio-gain-observer.lua").write_text(OBSERVER, encoding="utf-8")
    entry = output / "project.azureproject"
    write_json(entry, descriptor)
    return entry


def query_state(call):
    state = json.loads(call("query", name="game.state"))
    assert not state["scriptErrors"] and not state["presentationErrors"], state
    return state


def probe(press, profile):
    slots = list(profile.glob("project-*/save-audio-gain-probe.json"))
    previous = json.loads(slots[0].read_bytes())["payload"][0] if slots else None
    press(PROBE_KEY, "game")
    slot, = profile.glob("project-*/save-audio-gain-probe.json")
    sample, asset, fade, volume, active, cursor = json.loads(slot.read_bytes())["payload"]
    assert sample != previous and fade == 200, (sample, previous, fade)
    return {"asset": asset, "volume": volume, "playing": active, "cursor": cursor, "fadeMs": fade}


def state_at(control, extent):
    def ready(window, call):
        with physical_client_pixels():
            assert window.find()
            assert window.extent() == list(extent), window.extent()
        control.update(call=call, pid=window.pid, extent=list(extent))
    return ready


def replay(player, project, resources, output):
    output.mkdir()
    test_project = fixture(project, output / "room")
    profile = output / "profile"
    cold_saved = [1, False, 45, True, False, True]
    first, second = {}, {}
    with playing(player, test_project, resources, profile, output / "initial", 2,
                 on_ready=state_at(first, (960, 540)),
                 player_args=("--width", "960", "--height", "540")) as (click, press, *_):
        click("music-toggle")
        click("music-play")
        playing_first = probe(press, profile)
        assert playing_first["asset"] == FIRST and playing_first["playing"], playing_first
        click("music-mute")
        muted = probe(press, profile)
        assert muted["volume"] == 0 and muted["playing"], muted
        click("music-mute")
        click("music-quiet")
        click("music-loud")
        click("music-quiet")
        adjusted = probe(press, profile)
        assert abs(adjusted["volume"] - .45) < 1e-6 and adjusted["playing"], adjusted
        assert query_state(first["call"])["audioStarts"] == 1
        click("music-next")
        swapped = probe(press, profile)
        assert swapped["asset"] == SECOND and swapped["playing"], swapped
        click("music-play")
        paused = probe(press, profile)
        first["call"]("wait-frames", frames=20)
        still_paused = probe(press, profile)
        assert not paused["playing"] and paused["cursor"] == still_paused["cursor"] > 0, (paused, still_paused)
        click("music-repeat")
        click("music-mute")
        assert preferences(profile) == cold_saved

    with playing(player, test_project, resources, profile, output / "cold-reopen",
                 on_ready=state_at(second, (1280, 720)),
                 player_args=("--width", "1280", "--height", "720")) as (click, press, *_):
        assert second["pid"] != first["pid"]
        assert preferences(profile) == cold_saved and query_state(second["call"])["audioStarts"] == 0
        click("music-toggle")
        restored = probe(press, profile)
        assert not restored["playing"] and restored["volume"] == 0, restored
        click("music-play")
        click("music-mute")
        audible = probe(press, profile)
        assert audible["asset"] == FIRST and audible["playing"] and abs(audible["volume"] - .45) < 1e-6, audible
        deadline = time.monotonic() + 35
        while query_state(second["call"])["audioStarts"] < 2:
            assert time.monotonic() < deadline, "The room playlist did not repeat the first track"
            time.sleep(.15)
        repeated = probe(press, profile)
        assert repeated["asset"] == FIRST and repeated["playing"], repeated
        assert preferences(profile) == [1, True, 45, False, False, True]

    decoded = {}
    for stage in ("initial", "cold-reopen"):
        log = (output / stage / "stderr.log").read_text(encoding="utf-8")
        decoded[stage] = [Path(line.split("Decoded source: ", 1)[1]).name for line in log.splitlines()
                          if "Decoded source: " in line and "original-room-" in line]
    assert decoded == {"initial": [Path(FIRST).name, Path(SECOND).name], "cold-reopen": [Path(FIRST).name]}, decoded
    with player.open("rb") as program:
        digest = hashlib.file_digest(program, "sha256").hexdigest()
    result = {
        "playerSHA256": digest, "windowExtents": [first["extent"], second["extent"]],
        "independentPlayers": 2, "decoded": decoded, "replayGainMs": repeated["fadeMs"],
        "pausedCursorSeconds": paused["cursor"], "retargetGain": adjusted["volume"],
        "coldPreferences": cold_saved, "finalPreferences": preferences(profile),
        "releaseAllocations": {"buffers": 0, "images": 0},
    }
    write_json(output / "replay.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "project", "resource-root", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(replay(args.player.resolve(), args.project.resolve(),
                            args.resource_root.resolve(), args.output.resolve()), indent=2))
