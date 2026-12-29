"""Replay count-up pause and recovery in the integrated room's released Player."""

import argparse
import json
from pathlib import Path
import time

from test_notes_player import playing
from test_original_music_player import digest, write
from test_story_player import wait_for_slot
from test_unlock_room_player import save


def verify(player, project, resources, output):
    output.mkdir()
    profile = output / "profile"
    save(profile, project, "room-unlocks", [1, ["tutorial_01", "main_01"], [], []])
    storage, = profile.glob("project-*")
    mode = storage / "save-timer-mode.json"
    session = storage / "save-countup-session.json"

    with playing(player, project, resources, profile, output / "pause") as (click, _, _, capture):
        click("timer-sound-toggle", wait=8)
        click("timer-sound-countup")
        click("timer-sound-start-2")
        sound = wait_for_slot(profile, "timer-sound-settings", lambda value: value[2][0] == 2, 8)
        click("timer-sound-toggle")
        click("timer-mode-button")
        wait_for_slot(profile, "timer-mode", lambda value: value == [1, 1], 8)
        click("timer-toggle-button")
        time.sleep(2.4)
        assert not session.is_file(), "Unexpected checkpoint before pausing"
        click("timer-toggle-button")
        capture("paused.png")
        assert session.is_file(), "Pausing did not checkpoint before closing the Player"
        paused = json.loads(session.read_bytes())["payload"]
        assert paused[0] == 1 and 1 <= paused[1] < 60 and paused[2] == 0, paused

    with playing(player, project, resources, profile, output / "reopen") as (click, _, _, capture):
        recovered = wait_for_slot(profile, "countup-session", lambda value: value == [1, 0, paused[1]], 8)
        click("timer-sound-toggle", wait=8)
        click("timer-sound-countup")
        assert wait_for_slot(profile, "timer-sound-settings", lambda value: value == sound, 8) == sound
        capture("reopened-settings.png")
        click("timer-sound-toggle")

        future_mode = b'{"schemaVersion":1,"payload":[2,"future mode"]}'
        future_session = b'{"schemaVersion":1,"payload":[2,"future checkpoint"]}'
        mode.write_bytes(future_mode)
        session.write_bytes(future_session)
        click("timer-mode-button")
        click("timer-toggle-button")
        time.sleep(2.4)
        click("timer-toggle-button")
        assert mode.read_bytes() == future_mode
        assert session.read_bytes() == future_session

    assert mode.read_bytes() == future_mode and session.read_bytes() == future_session
    inputs = ["project.azureproject", "assets/room.azurelevel", "assets/timer.rml",
              "assets/pomodoro.lua", "assets/pomodoro.lua.azmeta", "timer-sound-receipt.json"]
    report = {
        "playerSHA256": digest(player),
        "inputSHA256": {name: digest(project.parent / name) for name in inputs},
        "pauseWhileRunning": paused,
        "reopened": recovered,
        "countupStartCue": sound[2][0],
        "protectedFutureMode": True,
        "protectedFutureCheckpoint": True,
        "independentPlayers": 2,
        "cleanAllocatorExits": 2,
        "captureSHA256": {name: digest(output / name) for name in ("pause/paused.png", "reopen/reopened-settings.png")},
    }
    write(output / "verification.json", report)
    print(json.dumps(report))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "project", "resources", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    verify(args.player, args.project, args.resources, args.output)
