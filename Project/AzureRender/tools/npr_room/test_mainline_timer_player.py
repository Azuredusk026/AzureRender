"""Run the original tutorial and a deterministic work settlement in the formal room."""

import argparse
import json
import math
import os
from pathlib import Path
import sys
import time

from tools.npr_room.reference_inventory import digest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_mounted_room_voice_player import TUTORIAL_ROWS
from test_notes_player import playing
from test_story_player import PREFIX, assert_locked, compare_voices, opened_voice, slot, wait_for_choice, wait_for_slot


def save_report(path, report):
    with path.open("x", encoding="utf-8", newline="\n") as stream:
        json.dump(report, stream, indent=2)
        stream.write("\n")


def tutorial(player, room, resources, profile, chapters, output):
    output.mkdir()
    assert slot(profile, "room-unlocks") is None
    chapter, = (chapter for chapter in chapters if chapter["group"] == "tutorial_01")
    voices = {row["row"]: Path(row["asset"]).name for row in chapter["commands"] if "asset" in row}
    player_logs = output / "player"
    started = time.monotonic()
    with playing(player, room, resources, profile, player_logs,
                 player_args=("--set", "runtime.maxFrameRate=60")) as (click, _, _, screenshot):
        def choose(number, name):
            wait_for_choice(screenshot, room.parent, number, 60, name)
            click(PREFIX + f"option-{number}")

        def wait_for_voice(row):
            deadline = time.monotonic() + 60
            while voices[row] not in opened_voice(player_logs):
                assert time.monotonic() < deadline, f"Tutorial voice row {row} did not start"
                time.sleep(.15)

        click(PREFIX + "start", wait=8)
        choose(1, "tutorial-initial")
        wait_for_voice(46)
        click(PREFIX + "heroine", wait=45)
        wait_for_voice(48)
        for number, final_row in enumerate((59, 64, 69, 76), start=1):
            choose(number, f"tutorial-tool-{number}")
            wait_for_voice(final_row)
        choose(1, "tutorial-closure")
        wait_for_slot(profile, "room-unlocks", lambda item: item[1] == ["tutorial_01"], 40)
        assert_locked(click)
    expected = [*TUTORIAL_ROWS, 80, 85, 86]
    compare_voices(output / "player", chapters, expected)
    saved, = profile.glob("project-*/save-room-unlocks.json")
    save_report(output / "verification.json", {
        "groups": ["tutorial_01"], "voiceRows": expected, "roomUnlocksSHA256": digest(saved),
        "wallSeconds": time.monotonic() - started, "pace": "ordinary Player",
    })


def work_actions(level, bindings, *, change_mode, duration):
    assert 0 < duration <= 12 * 60 * 60
    actions = [{"frame": 0, "action": "wait-level", "reference": level, "timeoutFrames": 4000},
               {"frame": 1, "action": "focus", "focused": True}]

    def press(frame, name):
        key, = bindings[name]
        actions.extend({"frame": frame + step, "action": "key", "key": key, "down": step == 0}
                       for step in range(2))

    if change_mode:
        press(18, "timer-mode")
    press(30, "timer-toggle")
    frames = math.ceil(duration * 4)
    press(31 + frames, "timer-reset")
    return {"schemaVersion": 1, "actions": actions}, frames


def work(player, room, resources, profile, output, seconds):
    output.mkdir()
    descriptor = json.loads(room.read_bytes())
    assert descriptor["startupScene"] == "assets:/boot.azurelevel"
    progress = slot(profile, "room-unlocks")
    assert progress is not None and progress[1][0] == "tutorial_01"
    previous = slot(profile, "work-calendar")
    previous_last = slot(profile, "countup-session")
    if previous is not None:
        assert previous[0] == 2 and previous[3] == 0, previous

    def total(ledger):
        return sum(value for _, days in ledger[1] for _, value in days) if ledger else 0
    actions, frames = work_actions("assets:/room.azurelevel", descriptor["runtime"]["input"],
                                   change_mode=slot(profile, "timer-mode") != [1, 1], duration=seconds)
    request = (output / "inputs.json").resolve()
    runtime_report = (output / "runtime.json").resolve()
    save_report(request, actions)
    started = time.monotonic()
    with playing(player, room, resources, profile, output / "player",
                 player_args=("--fixed-frame-step", "--capture-fps", "4", "--set", "runtime.maxFrameRate=60",
                              "--game-actions", str(request), "--runtime-report", str(runtime_report))):
        countup = wait_for_slot(
            profile, "countup-session",
            lambda value: value[1] == 0 and abs(value[2] - seconds) <= 1 and
            (value != previous_last or total(slot(profile, "work-calendar")) > total(previous)),
            max(30, frames / 10 + 25),
        )
        ledger = wait_for_slot(profile, "work-calendar", lambda value: value[0] == 2 and value[3] == 0
                               and total(value) > total(previous), 8)
        spent = total(ledger) - total(previous)
        assert abs(spent - seconds) <= 1, (spent, seconds)
        assert slot(profile, "room-unlocks") == progress
        assert slot(profile, "timer-mode") == [1, 1]
    ledger_path, = profile.glob("project-*/save-work-calendar.json")
    runtime = json.loads(runtime_report.read_bytes())
    assert runtime["replayedActions"] == len(actions["actions"])
    rendered, = [int(line.rsplit(" ", 1)[1]) for line in (output / "player/stdout.log").read_text(
        encoding="utf-8").splitlines() if "Rendered frames: " in line]
    save_report(output / "verification.json", {
        "scheduledGameSeconds": seconds, "settledGameSeconds": spent, "nominalWorkRenderFrames": frames,
        "renderedFrames": rendered, "roomReadyReplayDelayFrames": runtime["replayDelayedFrames"],
        "fixedSimulationSteps": runtime["fixedSteps"], "replayedActions": runtime["replayedActions"],
        "wallSeconds": time.monotonic() - started, "countup": countup, "ledger": ledger,
        "ledgerSHA256": digest(ledger_path), "groups": progress[1],
    })


def read_chapter(player, room, resources, profile, chapters, group, output):
    output.mkdir()
    ordered = [chapter["group"] for chapter in chapters]
    index = ordered.index(group)
    chapter = chapters[index]
    assert index > 0 and chapter["category"] == 1
    assert not any(row["command"] in ("Selection", "TutorialSelection", "StartTextLoop")
                   for row in chapter["commands"]), "Use the authored choice sequence for this chapter"
    assert slot(profile, "room-unlocks")[1] == ordered[:index]
    ledger, = profile.glob("project-*/save-work-calendar.json")
    expected_ledger = digest(ledger)
    assert slot(profile, "work-calendar")[2][0] >= chapter["unlockLevel"]
    voices = [row["row"] for row in chapter["commands"] if row.get("audioGuid")]
    player_logs = output / "player"
    started = time.monotonic()
    with playing(player, room, resources, profile, player_logs,
                 player_args=("--set", "runtime.maxFrameRate=60")) as (click, *_):
        click(PREFIX + "start", wait=8)
        wait_for_slot(profile, "room-unlocks", lambda item: item[1] == ordered[:index + 1], 180)
        assert digest(ledger) == expected_ledger
    compare_voices(player_logs, chapters, voices)
    after, = profile.glob("project-*/save-room-unlocks.json")
    assert digest(ledger) == expected_ledger
    save_report(output / "verification.json", {
        "groups": ordered[:index + 1], "voiceRows": voices, "roomUnlocksSHA256": digest(after),
        "wallSeconds": time.monotonic() - started, "ledgerSHA256": expected_ledger,
    })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "room", "resources", "profile", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    choice = parser.add_mutually_exclusive_group(required=True)
    choice.add_argument("--chapters", type=Path)
    choice.add_argument("--work-seconds", type=float)
    parser.add_argument("--chapter")
    args = parser.parse_args()
    if args.chapter and not args.chapters:
        parser.error("--chapter requires --chapters")
    paths = [getattr(args, name).resolve() for name in ("player", "room", "resources", "profile")]
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(paths[2])
    if args.chapters:
        chapters = json.loads(args.chapters.read_bytes())["chapters"]
        if args.chapter:
            read_chapter(*paths, chapters, args.chapter, args.output.resolve())
        else:
            tutorial(*paths, chapters, args.output.resolve())
    else:
        work(*paths, args.output.resolve(), args.work_seconds)
