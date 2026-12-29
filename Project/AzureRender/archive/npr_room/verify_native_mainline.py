"""Play four representative routes and the earned song in the formal native Player."""

import json
from pathlib import Path
import time

from tools.npr_room.reference_inventory import digest
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.test_mainline_timer_player import PREFIX, save_report, slot, wait_for_slot
from test_music_room_player import opened_tracks
from test_notes_player import playing
from test_room_ending_player import center_light
from test_room_scene_cues_player import sharing_pixels
from test_story_player import assert_locked, opened_voice, wait_for_choice
from test_story_instability_player import NODES


ENDING_CUE = "assets:/story-music/1fceae1d-e7dc-bf94-7b44-a912bddd4593.ogg"
ENDING_TRACK = "428d0ecc-81d7-1c75-09bf-0970e0608b5f"


def stage_observer(room, phase):
    observer = Path(__file__).resolve().with_name("mainline_native_observer.lua").read_bytes()
    script = room.parent / "assets/mainline-native-observer.lua"
    level = room.parent / "assets/room.azurelevel"
    if not script.exists():
        data = json.loads(level.read_bytes())
        assert not any(node["id"] == "mainline-native-observer" for node in data["nodes"])
        data["nodes"].append({"id": "mainline-native-observer", "components": {
            "azure.script": {"type": "azure.script", "version": 1,
                             "data": {"asset": "assets:/mainline-native-observer.lua"}},
        }})
        assert level.stat().st_nlink == 1
        level.write_text(json.dumps(data), encoding="utf-8")
    assert not script.exists() or script.stat().st_nlink == 1
    mounted = json.loads(level.read_bytes())
    camera, = (node["id"] for node in mounted["nodes"] if "azure.camera" in node["components"])
    key = "mainline-observation-" + phase.replace("_", "-")
    config = {"observationSlot": key, "observationNodes": list(map(list, NODES.items())),
              "observeDisturbance": phase == "main_29", "observeEnding": phase == "main_32",
              "endingTrack": ENDING_CUE, "observationCameraNode": camera}
    prefix = "".join("local " + name + " = " + lua_value(value) + "\n" for name, value in config.items())
    script.write_bytes(prefix.encode("utf-8") + observer)
    return key


def wait_for_voice(logs, filename, timeout=90):
    deadline = time.monotonic() + timeout
    while filename not in opened_voice(logs):
        assert time.monotonic() < deadline, filename
        time.sleep(.15)


def observe_credits(screenshot, deadline):
    step = 0
    while time.monotonic() < deadline:
        path = screenshot(f"credits-{step:02d}.png")
        luminance, bright = center_light(path)
        if luminance < 22 and bright > 20:
            return {"screenshotSHA256": digest(path), "luminance": luminance, "brightPixels": bright}
        path.unlink()
        step += 1
        time.sleep(.3)
    raise AssertionError("The original end credits did not appear")


def native_chapter(player, project, resources, profile, chapters, group, output):
    output.mkdir()
    ordered = [chapter["group"] for chapter in chapters]
    index = ordered.index(group)
    chapter = chapters[index]
    assert slot(profile, "room-unlocks")[1] == ordered[:index]
    ledger_path, = profile.glob("project-*/save-work-calendar.json")
    ledger_hash = digest(ledger_path)
    assert slot(profile, "work-calendar")[2][0] >= chapter["unlockLevel"]
    key = stage_observer(project, group)
    logs = output / "player"
    voice_files = {row["row"]: Path(row["asset"]).name for row in chapter["commands"] if row.get("audioGuid")}
    started = time.monotonic()
    visible = {}
    with playing(player, project, resources, profile, logs,
                 player_args=("--set", "runtime.maxFrameRate=60")) as (click, _, _, screenshot):
        if group == "main_14":
            baseline = sharing_pixels(screenshot("sharing-before.png"))
        click(PREFIX + "start", wait=8)
        if group == "main_14":
            wait_for_voice(logs, voice_files[425])
            during = sharing_pixels(screenshot("sharing-during.png"))
            assert during > baseline + 100, (baseline, during)
            wait_for_choice(screenshot, project.parent, 1, 25, "sharing-choice")
            click(PREFIX + "option-1")
        elif group == "main_32":
            wait_for_choice(screenshot, project.parent, 1, 45, "reunion-choice")
            click(PREFIX + "option-1")
            wait_for_voice(logs, voice_files[1016])
            visible["credits"] = observe_credits(screenshot, time.monotonic() + 25)
        wait_for_slot(profile, "room-unlocks", lambda row: row[1] == ordered[:index + 1], 180)
        if group == "main_14":
            after = sharing_pixels(screenshot("sharing-after.png"))
            assert after <= baseline + 100, (baseline, after)
            visible["sharePixels"] = [baseline, during, after]
    observed = [row for name in opened_voice(logs) for row, file in voice_files.items() if name == file]
    if group == "main_32":
        loop = {row["row"] for row in chapter["commands"] if row["command"] == "AddTextLoop"}
        assert loop.intersection(observed)
        assert [row for row in observed if row not in loop] == [row for row in voice_files if row not in loop]
    else:
        assert observed == list(voice_files), observed
    assert digest(ledger_path) == ledger_hash
    trace = slot(profile, key)
    if group == "main_13":
        _, holds, _, _ = trace[:4]
        (_, duration), = holds
        assert abs(duration - 1.4) <= .15, holds
        visible["hold"] = holds
    elif group == "main_14":
        sounds = json.loads((project.parent / "opening-story-room-receipt.json").read_bytes())["sceneSoundSHA256"]
        assert sounds
        audio_log = (logs / "stderr.log").read_text(encoding="utf-8")
        path = "6283ea96-db98-f574-a9a3-09fbcb7d8692"
        assert path in audio_log, "The original sharing cue was not decoded"
    elif group == "main_29":
        _, _, unrest, _ = trace[:4]
        assert unrest and max(row[2] for row in unrest) >= .29
        assert all(row[3] <= 1e-5 and row[4] == [0] * 5 for row in unrest), unrest
        visible["unstable"] = unrest
    elif group == "main_32":
        _, _, _, audio, ratio_peaks, camera_excursion = trace
        starts = [row for row in audio if row[2]]
        assert starts[0][3] == 123 and 123 <= starts[0][4] < 125 and starts[0][6] is False, audio
        assert any(row[3] == 0 and 0 <= row[4] < 2 and row[6] is False for row in starts[1:]), audio
        visible["directionMusic"] = audio
        visible["effectRatioPeaks"] = dict(zip(NODES, ratio_peaks, strict=True))
        assert visible["effectRatioPeaks"]["opening-story-blackout"] >= .49
        assert visible["effectRatioPeaks"]["opening-story-screen-move"] >= .29
        assert visible["effectRatioPeaks"]["opening-story-chromatic"] >= .19
        assert camera_excursion > .005
        visible["cameraExcursionMetres"] = camera_excursion
    save_report(output / "verification.json", {
        "groups": ordered[:index + 1], "voiceRows": observed, "ledgerSHA256": ledger_hash,
        "wallSeconds": time.monotonic() - started, "effects": visible,
    })


def cold_track(player, project, resources, profile, output):
    output.mkdir()
    logs = output / "player"
    expected_groups = ["tutorial_01", *(f"main_{i:02d}" for i in range(1, 33))]
    assert slot(profile, "room-unlocks")[1] == expected_groups
    before = {}
    for name in ("room-unlocks", "work-calendar", "timer-mode", "countup-session"):
        path, = profile.glob(f"project-*/save-{name}.json")
        before[name] = (path, digest(path))
    control = {}
    with playing(player, project, resources, profile, logs,
                 on_ready=lambda _, call: control.update(call=call)) as (click, _, _, screenshot):
        assert_locked(click)
        click("music-toggle")
        click("music-list")
        for _ in range(7):
            click("music-page-next")
        pages = digest(screenshot("eight-pages.png"))
        click("music-page-prev")
        click("music-page-prev")
        query = control["call"]
        before_play = json.loads(query("query", name="game.state"))["audioStarts"]
        click("music-select-5")
        deadline = time.monotonic() + 12
        while ENDING_TRACK not in opened_tracks(logs):
            assert time.monotonic() < deadline, "The newly-eligible song did not open"
            time.sleep(.15)
        after_play = json.loads(query("query", name="game.state"))["audioStarts"]
        assert after_play == before_play + 1, (before_play, after_play)
        assert opened_tracks(logs).count(ENDING_TRACK) == 1
        assert Path(ENDING_CUE).stem not in opened_tracks(logs)
        selected = digest(screenshot("without-you.png"))
    assert all(digest(path) == expected for path, expected in before.values())
    save_report(output / "verification.json", {
        "groups": expected_groups, "song": ENDING_TRACK, "nativeStreams": opened_tracks(logs),
        "pageEightSHA256": pages, "selectedSongSHA256": selected,
        "audioStartsBeforeSelect": before_play, "audioStartsAfterSelect": after_play,
        "saveSHA256": {name: value[1] for name, value in before.items()},
    })
