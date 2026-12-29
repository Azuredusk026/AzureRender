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


DUAL_PROBE = """
local sample = 0
function update()
    if not self:pressed("audio-gain-probe") then return end
    local first = assert(self:find("music-crossfade-first"))
    local second = assert(self:find("music-crossfade-second"))
    local function read(source)
        local kind = "azure.audio-source"
        assert(source:get(kind, "gainFadeMs") == 200)
        return {source:get(kind, "volume"), source:audio_playing(), source:audio_position()}
    end
    sample = sample + 1
    assert(self:try_write_save("music-crossfade-probe", {sample, read(first), read(second)}))
end
"""


def crossfade_fixture(project, output):
    entry = fixture(project, output)
    assets = entry.parent / "assets"
    level_path = assets / "room.azurelevel"
    level = json.loads(level_path.read_bytes())
    controller, = (node for node in level["nodes"] if node["id"] == "room-music")
    del controller["components"]["azure.audio-source"]
    for label, asset in (("first", FIRST), ("second", SECOND)):
        level["nodes"].append({"id": f"music-crossfade-{label}", "components": {
            "azure.audio-source": {"type": "azure.audio-source", "version": 1,
                                   "data": {"asset": asset, "volume": 0, "gainFadeMs": 200}},
        }})
    write_json(level_path, level)
    catalog = assets / "room-music-catalog.lua"
    with catalog.open("a", encoding="utf-8") as stream:
        stream.write("""
room_music_crossfade_sources = {
    [room_music_catalog[1][1]] = "music-crossfade-first",
    [room_music_catalog[2][1]] = "music-crossfade-second",
}
""")
    (assets / "audio-gain-observer.lua").write_text(DUAL_PROBE, encoding="utf-8")
    return entry


def replay_live_crossfade(player, project, resources, output, warm_cache):
    from test_story_player import slot, wait_for_slot

    output.mkdir()
    entry = crossfade_fixture(project, output / "room")
    if warm_cache is not None:
        install_marker = player.parent.parent / "share/AzureRender/runtime-build.json"
        if not install_marker.is_file():
            raise ValueError("The isolated Vulkan cache requires an installation layout")
        cache_dir = entry.parent / ".azure/cache/vulkan"
        cache_dir.mkdir(parents=True)
        shutil.copyfile(warm_cache, cache_dir / warm_cache.name)
    profile = output / "profile"
    initial, cold = {}, {}

    def ready(control):
        def capture(window, call):
            state_at(control, (1280, 720))(window, call)
            assert process_image(window.pid).samefile(player)
            assert json.loads(call("query", name="render.sampling"))["outputExtent"] == [1280, 720]
            call("input", domain="game", event={"action": "focus", "focused": True})
            call("wait-frames", frames=2)
        return capture

    def read_sources(press):
        previous = slot(profile, "music-crossfade-probe")
        press(PROBE_KEY, "game")
        _, first, second = wait_for_slot(profile, "music-crossfade-probe",
                                         lambda current: previous is None or current[0] != previous[0], 6)
        return [first, second]

    options = ("--width", "1280", "--height", "720")
    with playing(player, entry, resources, profile, output / "initial", 3,
                 on_ready=ready(initial), player_args=options) as (click, press, *_):
        click("music-toggle")
        click("music-play")
        before = read_sources(press)
        assert before[0][0:2] == [.5, True] and before[1][0:2] == [0, False], before
        click("music-next")
        overlap = read_sources(press)
        assert overlap[0][0:2] == [0, True] and overlap[1][0:2] == [.5, True], overlap
        assert overlap[0][2] > before[0][2] and overlap[1][2] > 0, overlap
        assert query_state(initial["call"])["audioStarts"] == 2

        click("music-toggle")
        click("timer-toggle-button")
        assert query_state(initial["call"])["audioStarts"] == 3
        click("music-toggle")
        click("music-next")
        reversed_mix = read_sources(press)
        assert reversed_mix[0][0:2] == [.5, True] and reversed_mix[1][0:2] == [0, True], reversed_mix
        assert all(after[2] > prior[2] for after, prior in zip(reversed_mix, overlap)), reversed_mix
        assert query_state(initial["call"])["audioStarts"] == 3, "Reversal restarted a source"

        click("music-play")
        paused = read_sources(press)
        initial["call"]("wait-frames", frames=18)
        held = read_sources(press)
        assert paused == held and all(not source[1] and source[2] > 0 for source in paused), (paused, held)
        click("music-quiet")
        saved = [1, False, 45, False, False, False]
        assert preferences(profile) == saved

    with playing(player, entry, resources, profile, output / "cold-reopen", 2,
                 on_ready=ready(cold), player_args=options) as (click, press, *_):
        assert cold["pid"] != initial["pid"]
        assert preferences(profile) == saved and query_state(cold["call"])["audioStarts"] == 0
        restored = read_sources(press)
        assert all(source == [0, False, 0] for source in restored), restored
        click("music-toggle")
        click("music-play")
        click("music-next")
        cold_overlap = read_sources(press)
        assert cold_overlap[0][0:2] == [0, True] and cold_overlap[1][1], cold_overlap
        assert abs(cold_overlap[1][0] - .45) < 1e-6, cold_overlap

    for phase in ("initial", "cold-reopen"):
        log = (output / phase / "stderr.log").read_text(encoding="utf-8")
        expected = [Path(FIRST).name, Path(SECOND).name]
        if phase == "initial":
            expected.append("timer-start.wav")
        if warm_cache is not None:
            expected_bytes = warm_cache.stat().st_size - 52
            assert f"Pipeline cache loaded: bytes={expected_bytes}, state=loaded" in log
        for asset in expected:
            assert any("Decoded source:" in line and asset in line for line in log.splitlines()), asset
    with player.open("rb") as program:
        digest = hashlib.file_digest(program, "sha256").hexdigest()
    result = {
        "playerSHA256": digest, "extent": initial["extent"], "independentPlayers": 2,
        "pids": [initial["pid"], cold["pid"]], "fadeMs": 200,
        "coldAudioStarts": [0, 2], "audioStartsBeforeAndAfterReversal": [3, 3],
        "firstOverlap": overlap, "reversedOverlap": reversed_mix, "pausedSources": paused,
        "independentTimerCueStarts": 1, "coldPreferences": saved, "coldOverlap": cold_overlap,
        "cleanExits": 2,
    }
    write_json(output / "replay.json", result)
    return result


ROOM_AUDIO_LAYOUTS = ((1280, 720), (1280, 800), (1920, 1080))
CUE_NODES = ("timer-start", "timer-start-b", "timer-start-c", "timer-pause",
             "timer-finish", "timer-finish-b", "timer-finish-c")
THREE_PROBE_SLOT = "room-audio-layout-probe"
THREE_PROBE = """
local slot = "room-audio-layout-probe"
local component = "azure.audio-source"
local sources, cues, tracks = {}, {}, {}
local serial, music

function init()
    local previous = self:read_save(slot)
    serial = previous and previous[1] or 0
    music = assert(self:find("room-music"))
    for _, track in ipairs(room_music_catalog) do
        if not track[6] then tracks[#tracks + 1] = {track[1], track[2], track[3]} end
    end
    for index, node in ipairs(cueNodes) do
        sources[index] = assert(self:find(node))
        cues[index] = {sources[index]:get(component, "asset"), 0}
    end
end

local active = {}
function update()
    for index, source in ipairs(sources) do
        local playing = source:audio_playing()
        if playing and not active[index] then cues[index][2] = cues[index][2] + 1 end
        active[index] = playing
    end
    if self:pressed("audio-gain-probe") then
        serial = serial + 1
        assert(self:try_write_save(slot, {serial, tracks, cues, {
            music:get(component, "asset") or "", music:get(component, "volume"),
            music:audio_playing(), music:audio_position()
        }}))
    end
end
"""


def three_audio_fixture(project, output, warm_cache):
    entry = fixture(project, output)
    assets = entry.parent / "assets"
    level_path = assets / "room.azurelevel"
    room = json.loads(level_path.read_bytes())
    observer, = (node for node in room["nodes"] if node["id"] == "audio-gain-observer")
    observer["components"]["azure.script"]["data"]["librarySet"] = "assets:/room-music.azlualibs"
    write_json(level_path, room)
    nodes = ", ".join(json.dumps(node) for node in CUE_NODES)
    (assets / "audio-gain-observer.lua").write_text(
        "local cueNodes = {" + nodes + "}\n" + THREE_PROBE, encoding="utf-8")
    cache = output / ".azure/cache/vulkan"
    cache.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache / warm_cache.name)
    return entry


def replay_live_three_audio(player, project, resources, output, warm_cache):
    import wave
    from test_story_player import slot, wait_for_slot

    if not (player.parent.parent / "share/AzureRender/runtime-build.json").is_file():
        raise ValueError("Use a Player installation layout for the isolated cache")
    output.mkdir()
    entry = three_audio_fixture(project, output / "room", warm_cache)
    profile = output / "profile"
    managed_cache = entry.parent / ".azure/cache/vulkan" / warm_cache.name
    assets_mount, = (item["path"] for item in json.loads(project.read_bytes())["mounts"] if item["name"] == "assets")
    source_assets = project.parent / assets_mount
    inventory = {}
    for path in sorted(source_assets.rglob("*.wav")):
        with wave.open(str(path)) as audio:
            assert audio.getnframes() > 0 and audio.getframerate() > 0, path
            reference = "assets:/" + path.relative_to(source_assets).as_posix()
            inventory[reference] = round(audio.getnframes() / audio.getframerate(), 4)

    def sample(press):
        previous = slot(profile, THREE_PROBE_SLOT)
        press(PROBE_KEY, "game")
        return wait_for_slot(profile, THREE_PROBE_SLOT,
                             lambda data: previous is None or data[0] > previous[0], 6)

    def ready(window, call):
        state_at(control, extent)(window, call)
        assert process_image(window.pid).samefile(player)
        framebuffer = json.loads(call("query", name="render.sampling"))["outputExtent"]
        assert framebuffer == list(extent), framebuffer
        control["framebuffer"] = framebuffer
        call("input", domain="game", event={"action": "focus", "focused": True})
        call("wait-frames", frames=2)

    sessions = []
    saved_music = saved_cues = story = None
    for index, extent in enumerate(ROOM_AUDIO_LAYOUTS):
        size = f"{extent[0]}x{extent[1]}"
        phase = output / size
        control = {}
        choice = index + 1
        volume = 50 - choice * 5
        cache_payload = managed_cache.stat().st_size - 52
        options = ("--width", str(extent[0]), "--height", str(extent[1]),
                   "--fixed-frame-step", "--set", "runtime.maxFrameRate=60")
        with physical_client_pixels(), playing(player, entry, resources, profile, phase,
                                              on_ready=ready, player_args=options) as (click, press, type_text, _):
            call = control["call"]
            assert query_state(call)["audioStarts"] == 0
            _, tracks, cues, cold_music = sample(press)
            assert [track[1] for track in tracks] == [FIRST, SECOND], tracks
            assert len({track[0] for track in tracks}) == len(tracks)
            assert set(inventory) == {track[1] for track in tracks} | {cue[0] for cue in cues}, inventory
            assert cold_music[2:] == [False, 0] and all(count == 0 for _, count in cues), (cold_music, cues)
            restored_music, restored_cues = slot(profile, "music"), slot(profile, "timer-sound-settings")
            assert restored_music == saved_music and restored_cues == saved_cues
            if saved_music:
                assert math.isclose(cold_music[1], saved_music[2] / 100, abs_tol=1e-6), cold_music

            click("music-toggle")
            click("music-play")
            first = sample(press)[3]
            assert first[0] == FIRST and first[2] and first[3] > 0, first
            click("music-next")
            second = sample(press)[3]
            assert second[0] == SECOND and second[2] and second[3] > 0, second
            click("music-quiet")
            click("music-play")
            paused = sample(press)[3]
            call("wait-frames", frames=18)
            assert sample(press)[3] == paused and paused[0] == SECOND and not paused[2] and paused[3] > 0, paused
            assert math.isclose(paused[1], volume / 100, abs_tol=1e-6), paused
            saved_music = [1, False, volume, False, False, False]
            assert preferences(profile) == saved_music and query_state(call)["audioStarts"] == 2
            click("music-toggle")

            click("timer-sound-toggle")
            if index == 0:
                click("timer-sound-start-volume")
                press(269)
                press(259)
                press(259)
                type_text("55")
            click(f"timer-sound-start-{choice}")
            click(f"timer-sound-finish-{choice}")
            click("timer-sound-toggle")
            saved_cues = [1, [choice, 55, 0, choice, 50, 0], [1, 50, 0, 1, 50, 0]]
            assert slot(profile, "timer-sound-settings") == saved_cues
            call("wait-frames", frames=26)
            prior = dict(sample(press)[2])
            observed = []
            for button, cue in zip(("timer-toggle-button", "timer-toggle-button", "timer-end-button"),
                                   (index, 3, index + 4), strict=True):
                starts = query_state(call)["audioStarts"]
                click(button)
                counts = dict(sample(press)[2])
                played = cues[cue][0]
                assert counts == (prior | {played: prior[played] + 1}), (played, prior, counts)
                assert query_state(call)["audioStarts"] == starts + 1
                prior = counts
                observed.append(played)

            starts = query_state(call)["audioStarts"]
            if index > 0:
                assert slot(profile, "room-unlocks") == story
                click("opening-story-log", wait=8)
                click("opening-story-replay-1", wait=8)
            else:
                click("opening-story-start")
            click("opening-story-auto", wait=8)
            option = 2 if index != 1 else 1
            click(f"opening-story-option-{option}", wait=15)
            call("wait-frames", frames=58)
            click("opening-story-next", wait=8)
            story = wait_for_slot(profile, "room-unlocks", lambda data: data[1] == ["harbor-lights"], 8)
            assert query_state(call)["audioStarts"] == starts
        stderr = (phase / "stderr.log").read_text(encoding="utf-8")
        for asset in [FIRST, SECOND, *observed]:
            assert any(line.endswith(Path(asset).name) and "Decoded source:" in line for line in stderr.splitlines()), asset
        assert f"Pipeline cache loaded: bytes={cache_payload}, state=loaded" in stderr
        sessions.append({"pid": control["pid"], "client": control["extent"], "framebuffer": control["framebuffer"],
                         "restoredMusic": restored_music, "restoredTimerCues": restored_cues,
                         "musicSaved": saved_music, "timerCuesSaved": saved_cues,
                         "warmCachePayloadBytes": cache_payload,
                         "playedMusic": [first[0], second[0]], "pausedSeconds": paused[3],
                         "playedTimerCues": observed, "chapterChoice": option,
                         "chapterLogReplay": index > 0, "cleanExit": True})
        write_json(output / "layout-progress.json", sessions)

    assert len({row["pid"] for row in sessions}) == 3
    assert len({asset for row in sessions for asset in row["playedTimerCues"]}) == len(CUE_NODES)
    with player.open("rb") as program:
        digest = hashlib.file_digest(program, "sha256").hexdigest()
    result = {"playerSHA256": digest, "parsedPlaylist": tracks, "playableTracks": len(tracks),
              "mountedWaveDurationsSeconds": inventory, "layouts": sessions, "chapterProgress": story,
              "cleanExits": 3}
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
    parser.add_argument("--live-crossfade", action="store_true", help="Replay the existing music panel with two bound sources")
    parser.add_argument("--live-three-audio", action="store_true", help="Replay room audio on one profile at three window sizes")
    parser.add_argument("--warm-cache", type=Path, help="Seed the managed project's Vulkan cache")
    args = parser.parse_args()
    player, resources, output = (value.resolve() for value in (args.player, args.resource_root, args.output))
    if args.live_three_audio:
        if args.project is None or args.warm_cache is None or args.live_room or args.live_crossfade:
            parser.error("--live-three-audio requires --project, --warm-cache, and a separate replay")
        result = replay_live_three_audio(player, args.project.resolve(), resources, output, args.warm_cache.resolve())
    elif args.live_crossfade:
        if args.project is None or args.live_room:
            parser.error("--live-crossfade requires --project and a separate replay")
        result = replay_live_crossfade(player, args.project.resolve(), resources, output, args.warm_cache)
    elif args.live_room:
        if args.project is None:
            parser.error("--live-room requires --project")
        result = replay_live_room(player, args.project.resolve(), resources, output)
    elif args.cold_room_from:
        result = replay_cold(player, args.cold_room_from.resolve(), resources, output)
    else:
        result = replay(player, args.project.resolve(), resources, output)
    print(json.dumps(result, indent=2))
