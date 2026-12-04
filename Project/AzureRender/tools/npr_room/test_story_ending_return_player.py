"""Observe the formal final chapter until the normal Room accepts keyboard input."""

import argparse
import json
from pathlib import Path
import time

from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_formal_story_motion_player import ClipPositions, track_clip
from tools.npr_room.test_joined_room_player import physical_client_pixels, start_scene_order
from tools.npr_room.test_mainline_timer_player import PREFIX, save_report, slot, wait_for_slot
from tools.npr_room.verify_native_mainline import cold_track, observe_credits
from test_notes_player import playing
from test_story_player import opened_voice, wait_for_choice


OBSERVATION = "main32-ending-return-observation"
PRESERVED_SLOTS = ("room-unlocks", "work-calendar", "countup-session", "timer-mode", "notes", "todo")


def artifact_photo(shot, name):
    return digest(shot(name))


def ending_idle(evidence):
    return (evidence is not None and evidence[7] and not evidence[4] and not evidence[6]
            and all(abs(value) < 1e-5 for value in evidence[2]) and evidence[13] == "idle")


def replay(managed):
    player = managed / "runtime/bin/AzurePlayer.exe"
    room = managed / "room/project.azureproject"
    profile = managed / "profile"
    resources = managed / "resources"
    logs = managed / "ending-return"
    chapters = json.loads((managed / "chapters.json").read_bytes())["chapters"]
    chapter = chapters[-1]
    assert chapter["group"] == "main_32"
    source_voices = {row["row"]: Path(row["asset"]).name for row in chapter["commands"] if row.get("audioGuid")}
    expected = {name: slot(profile, name) for name in PRESERVED_SLOTS}
    assert expected["room-unlocks"][1][-1] == "main_32"
    poses, samples, control = ClipPositions(), [], {}

    def ready(window, call):
        assert window.extent() == [1280, 720]
        control.update(call=call, pid=window.pid)

    def preserve():
        assert {name: slot(profile, name) for name in PRESERVED_SLOTS} == expected

    with physical_client_pixels(), playing(player, room, resources, profile, logs, on_ready=ready,
                 player_args=("--set", "runtime.maxFrameRate=60")) as (click, press, _, shot):
        call = control["call"]
        assert start_scene_order(room, logs) == ["boot", "asset-load", "entry", "transition", "room"]
        preserve()
        initial = wait_for_slot(profile, OBSERVATION, lambda row: row is not None and not row[7], 12)
        first_photo = artifact_photo(shot, "room-before.png")
        click(PREFIX + "log", wait=6)
        for _ in range(5):
            click(PREFIX + "log-next", wait=5)
        click(PREFIX + "replay-33", wait=7)

        def sampled(shot_name):
            track_clip(call, poses, samples)
            return shot(shot_name)

        def voice_at(row, timeout):
            end = time.monotonic() + timeout
            expected_voice = source_voices[row]
            while expected_voice not in opened_voice(logs):
                track_clip(call, poses, samples)
                assert time.monotonic() < end, (row, expected_voice)
                time.sleep(.08)

        wait_for_choice(sampled, room.parent, 1, 42, "last-option")
        click(PREFIX + "option-1")
        voice_at(1016, 90)
        credits = observe_credits(sampled, time.monotonic() + 32)
        voice_at(1027, 26)
        end = time.monotonic() + 22
        last = None
        while time.monotonic() < end:
            track_clip(call, poses, samples)
            last = slot(profile, OBSERVATION)
            if samples[-1][1] == 0 and ending_idle(last):
                break
            time.sleep(.08)
        else:
            raise AssertionError(("The final pose or effects did not settle", samples[-1], last))

        assert last[3][1] >= .29 and last[3][2] >= .49 and last[3][3] >= .19 and last[3][4] >= .19, last
        assert last[12] > .005
        returned_photo = artifact_photo(shot, "room-after.png")
        click("notes-toggle", wait=6)
        click("note-text", wait=6)
        press(269)
        click("notes-toggle")
        stable = wait_for_slot(profile, OBSERVATION, lambda row: ending_idle(row) and row[1] > last[1], 6)
        assert stable[10:12] == last[10:12], (stable, last)
        preserve()
    preserve()
    decoded = [row for name in opened_voice(logs) for row, source in source_voices.items() if source == name]
    tail = [row for row in source_voices if row >= 998]
    assert decoded[0] in (985, 986, 987, 988) and decoded[1:] == tail, decoded
    camera_body = poses.receipt()
    assert all(clip in camera_body for clip in (35, 34, 18)), camera_body
    assert camera_body[35]["firstFrame"] < camera_body[34]["firstFrame"] < camera_body[18]["firstFrame"]
    assert 1.30 <= camera_body[18]["time"][1] <= 1.60, camera_body[18]
    summary = {
        "pid": control["pid"], "originalChoice": 1, "voiceRows": decoded,
        "credits": credits, "initialRoomSHA256": first_photo, "restoredRoomSHA256": returned_photo,
        "initialObservation": initial, "lastObservation": last, "stableObservation": stable,
        "tailClipSamples": poses.receipt(),
        "frames": samples, "regularRoomKeyboardAccepted": True, "preservedSlots": list(PRESERVED_SLOTS),
        "cleanExit": True,
    }
    save_report(managed / "ending-return-native.json", summary)
    cold_track(player, room, resources, profile, managed / "cold")
    preserve()
    save_report(managed / "ending-return-summary.json", {
        "nativeSHA256": digest(managed / "ending-return-native.json"),
        "coldSHA256": digest(managed / "cold/verification.json"),
        "playerSHA256": digest(player),
    })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--managed", type=Path, required=True)
    replay(parser.parse_args().managed.resolve())
