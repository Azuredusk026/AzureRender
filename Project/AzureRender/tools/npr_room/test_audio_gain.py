"""Replay room audio controls and cold restoration in native Players."""

import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import math
from pathlib import Path
from secrets import token_hex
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


COLD_EXTENT = (1920, 1080)
COLD_SLOT = "audio-gain-cold-probe"
COLD_OBSERVER = """
local first, finished
function update()
    if finished then return end
    local music = assert(self:find("room-music"))
    local ambient = assert(self:find("audio-gain-ambient-source"))
    local cursor = ambient:audio_position()
    if not ambient:audio_playing() or cursor <= 0 then return end
    local kind = "azure.audio-source"
    local current = {music:get(kind, "volume"), music:audio_playing(), music:audio_position(),
        cursor, ambient:get(kind, "asset"), ambient:get(kind, "volume"),
        ambient:get(kind, "loop"), ambient:get(kind, "gainFadeMs")}
    if not first then
        first = current
    elseif cursor >= first[4] + .2 then
        assert(self:try_write_save("audio-gain-cold-probe", {probeNonce, first, current}))
        finished = true
    end
end
"""


def process_image(pid):
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel.OpenProcess.argtypes = (wintypes.DWORD, wintypes.BOOL, wintypes.DWORD)
    kernel.OpenProcess.restype = wintypes.HANDLE
    kernel.QueryFullProcessImageNameW.argtypes = (
        wintypes.HANDLE, wintypes.DWORD, wintypes.LPWSTR, ctypes.POINTER(wintypes.DWORD))
    kernel.CloseHandle.argtypes = (wintypes.HANDLE,)
    handle = kernel.OpenProcess(0x1000, False, pid)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        path = ctypes.create_unicode_buffer(32768)
        size = wintypes.DWORD(len(path))
        if not kernel.QueryFullProcessImageNameW(handle, 0, path, ctypes.byref(size)):
            raise ctypes.WinError(ctypes.get_last_error())
        return Path(path.value)
    finally:
        kernel.CloseHandle(handle)


def replay_cold(player, prior, resources, output):
    from test_story_player import slot, wait_for_slot

    output.mkdir()
    room = output / "room"
    profile = output / "profile"
    shutil.copytree(prior / "room", room, ignore=shutil.ignore_patterns(".azure"))
    shutil.copytree(prior / "profile", profile)
    music = [1, False, 45, False, False, False]
    ambient = [1, [[1, 55, False]]]
    assert preferences(profile) == music and slot(profile, "ambient") == ambient
    legacy_probe = slot(profile, "audio-gain-probe")
    assert legacy_probe is not None and slot(profile, COLD_SLOT) is None
    nonce = token_hex(16)
    (room / "assets/audio-gain-observer.lua").write_text(
        f'local probeNonce = "{nonce}"\n' + COLD_OBSERVER, encoding="utf-8")
    control = {}

    def ready(window, call):
        state_at(control, COLD_EXTENT)(window, call)
        assert process_image(window.pid).samefile(player)
        extent = json.loads(call("query", name="render.sampling"))["outputExtent"]
        assert extent == list(COLD_EXTENT), extent
        control["framebuffer"] = extent

    phase = output / "cold-reopen"
    with playing(player, room / "project.azureproject", resources, profile, phase, 1, on_ready=ready,
                 player_args=("--width", "1920", "--height", "1080")) as (click, *_):
        _, first, second = wait_for_slot(profile, COLD_SLOT, lambda record: record[0] == nonce, 12)
        for sample in (first, second):
            volume, active, _, cursor, asset, gain, loop, fade = sample
            assert not active and math.isclose(volume, .45, abs_tol=1e-6), sample
            assert cursor > 0 and asset == SECOND and math.isclose(gain, .55, abs_tol=1e-6), sample
            assert loop and fade == 200, sample
        assert first[2] == second[2] == 0 and second[3] > first[3], (first, second)
        click("music-toggle")
        click("music-toggle")
        click("ambient-toggle")
        assert query_state(control["call"])["audioStarts"] == 1
        assert preferences(profile) == music and slot(profile, "ambient") == ambient
        assert slot(profile, "audio-gain-probe") == legacy_probe

    with player.open("rb") as program:
        digest = hashlib.file_digest(program, "sha256").hexdigest()
    result = {
        "playerSHA256": digest, "pid": control["pid"], "windowExtent": control["extent"],
        "framebufferExtent": control["framebuffer"], "freshProbeSlot": COLD_SLOT,
        "musicVolumePercent": 45, "pausedCursorsSeconds": [first[2], second[2]],
        "ambientVolumePercent": 55, "ambientLoop": True, "ambientCursorsSeconds": [first[3], second[3]],
        "preferences": {"music": music, "ambient": ambient}, "cleanExit": True,
    }
    write_json(output / "replay.json", result)
    return result


def replay_live_room(player, project, resources, output):
    from test_story_player import slot, wait_for_slot

    output.mkdir()
    profile = output / "profile"
    sessions = []
    music_volume = 50
    saved_countup = None

    for index, extent in enumerate(((1280, 720), (1280, 720), (1280, 800), (1920, 1080))):
        phase = output / ("seed" if index == 0 else f"cold-{extent[0]}x{extent[1]}")
        control = {}

        def ready(window, call):
            state_at(control, extent)(window, call)
            assert process_image(window.pid).samefile(player)
            framebuffer = json.loads(call("query", name="render.sampling"))["outputExtent"]
            assert framebuffer == list(extent), framebuffer
            control["framebuffer"] = framebuffer

        def starts():
            return query_state(control["call"])["audioStarts"]

        with playing(player, project, resources, profile, phase, on_ready=ready,
                     player_args=("--width", str(extent[0]), "--height", str(extent[1]),
                                  "--fixed-frame-step")) as (click, *_):
            recovered = None
            if saved_countup is None:
                click("timer-mode-button")
            else:
                assert starts() == 0, "Cold room should start with music paused and timer idle"
                assert preferences(profile) == [1, False, music_volume, False, False, False]
                recovered = wait_for_slot(profile, "countup-session",
                                          lambda value: value == [1, 0, saved_countup], 8)
            assert slot(profile, "timer-mode") == [1, 1]
            baseline = starts()

            click("music-toggle")
            click("music-play")
            assert starts() == baseline + 1, "Music playback must start one source"
            click("music-quiet" if music_volume == 50 else "music-loud")
            music_volume = 45 if music_volume == 50 else 50
            assert preferences(profile) == [1, True, music_volume, False, False, False]
            assert starts() == baseline + 1, "Music volume changes must preserve the source"
            click("music-toggle")

            click("timer-toggle-button")
            assert starts() == baseline + 2, "Starting the timer must play one independent cue"
            control["call"]("wait-frames", frames=80)
            click("timer-toggle-button")
            assert starts() == baseline + 3, "Pausing the timer must play one independent cue"
            checkpoint = wait_for_slot(profile, "countup-session",
                                       lambda value: value[0] == 1 and value[1] > 0, 8)
            saved_countup = checkpoint[1]

            click("music-toggle")
            click("music-play")
            assert preferences(profile) == [1, False, music_volume, False, False, False]
            assert starts() == baseline + 3, "Pausing music must preserve the playback instance"

        log = (phase / "stderr.log").read_text(encoding="utf-8")
        for asset in ("original-room-01.wav", "timer-start.wav", "timer-finish.wav"):
            assert any("Decoded source:" in line and asset in line for line in log.splitlines()), asset
        sessions.append({"stage": phase.name, "pid": control["pid"], "client": control["extent"],
                         "framebuffer": control["framebuffer"], "recoveredCountup": recovered,
                         "savedCountup": checkpoint, "savedMusic": preferences(profile),
                         "musicStarts": 1, "timerCueStarts": 2, "cleanExit": True})

    assert len({session["pid"] for session in sessions}) == len(sessions)
    with player.open("rb") as program:
        digest = hashlib.file_digest(program, "sha256").hexdigest()
    result = {"playerSHA256": digest, "project": str(project), "sessions": sessions}
    write_json(output / "replay.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resource-root", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    input_source = parser.add_mutually_exclusive_group(required=True)
    input_source.add_argument("--project", type=Path)
    input_source.add_argument("--cold-room-from", type=Path, help="Replay and profile directory from an existing room run")
    parser.add_argument("--live-room", action="store_true", help="Replay music and timer audio in the project in place")
    args = parser.parse_args()
    player, resources, output = (value.resolve() for value in (args.player, args.resource_root, args.output))
    if args.live_room:
        if args.project is None:
            parser.error("--live-room requires --project")
        result = replay_live_room(player, args.project.resolve(), resources, output)
    elif args.cold_room_from:
        result = replay_cold(player, args.cold_room_from.resolve(), resources, output)
    else:
        result = replay(player, args.project.resolve(), resources, output)
    print(json.dumps(result, indent=2))
