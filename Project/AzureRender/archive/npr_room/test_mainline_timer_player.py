"""Replay the formal tutorial, work settlements, and consecutive main chapters."""

import argparse
from datetime import date
import json
import math
import os
from pathlib import Path
import re
import subprocess
import sys
import time
import unittest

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


def work(player, room, resources, profile, output, seconds, headless=False):
    output.mkdir()
    descriptor = json.loads(room.read_bytes())
    assert descriptor["startupScene"] == "assets:/boot.azurelevel"
    progress = slot(profile, "room-unlocks")
    assert progress is not None and progress[1] and progress[1][0] == "tutorial_01"
    previous = slot(profile, "work-calendar")
    previous_last = slot(profile, "countup-session")
    if previous is not None:
        assert previous[0] == 2 and previous[3] == 0, previous

    def total(ledger):
        return sum(value for _, days in ledger[1] for _, value in days) if ledger else 0

    def settlement():
        countup = wait_for_slot(
            profile, "countup-session",
            lambda value: value[1] == 0 and abs(value[2] - seconds) <= 1 and
            (value != previous_last or total(slot(profile, "work-calendar")) > total(previous)),
            max(30, frames / 10 + 25),
        )
        ledger = wait_for_slot(profile, "work-calendar", lambda value: value[0] == 2 and value[3] == 0
                               and total(value) > total(previous), 8)
        return countup, ledger

    actions, frames = work_actions("assets:/room.azurelevel", descriptor["runtime"]["input"],
                                   change_mode=slot(profile, "timer-mode") != [1, 1], duration=seconds)
    request = (output / "inputs.json").resolve()
    runtime_report = (output / "runtime.json").resolve()
    save_report(request, actions)
    arguments = ("--fixed-frame-step", "--capture-fps", "4", "--game-actions", str(request),
                 "--runtime-report", str(runtime_report))
    started = time.monotonic()
    first_date = date.today()
    logs = output / "player"
    if headless:
        logs.mkdir()
        # Give asynchronous room assembly a paced startup budget before the input sequence.
        smoke_frames = actions["actions"][-1]["frame"] + 2400
        command = [str(player), "--project", str(room), "--resource-root", str(resources),
                   "--save-root", str(profile), "--headless", "--width", "640", "--height", "360",
                   "--smoke-frames", str(smoke_frames), "--set", "runtime.maxFrameRate=180", *arguments]
        save_report(output / "player-command.json", command)
        with ((logs / "stdout.log").open("w", encoding="utf-8") as stdout,
              (logs / "stderr.log").open("w", encoding="utf-8") as stderr):
            subprocess.run(command, cwd=logs, stdout=stdout, stderr=stderr, check=True)
        assert "Allocator after unload: buffers=0 images=0" in (logs / "stdout.log").read_text(encoding="utf-8")
        countup, ledger = settlement()
    else:
        with playing(player, room, resources, profile, logs,
                     player_args=("--set", "runtime.maxFrameRate=60", *arguments)):
            countup, ledger = settlement()
    last_date = date.today()
    spent = total(ledger) - total(previous)
    assert abs(spent - seconds) <= 1, (spent, seconds)
    credit_dates = verify_credit_dates(previous, ledger, spent, first_date, last_date)
    assert slot(profile, "room-unlocks") == progress
    assert slot(profile, "timer-mode") == [1, 1]
    ledger_path, = profile.glob("project-*/save-work-calendar.json")
    runtime = json.loads(runtime_report.read_bytes())
    assert runtime["replayedActions"] == len(actions["actions"])
    assert not runtime["scriptErrors"] and not runtime["presentationErrors"]
    assert runtime["scene"] == "room" and not runtime["routeFrames"][-1]["loadError"]
    rendered, = [int(line.rsplit(" ", 1)[1]) for line in (logs / "stdout.log").read_text(
        encoding="utf-8").splitlines() if "Rendered frames: " in line]
    report = {
        "headless": headless, "scheduledGameSeconds": seconds, "settledGameSeconds": spent,
        "nominalWorkRenderFrames": frames, "renderedFrames": rendered,
        "roomReadyReplayDelayFrames": runtime["replayDelayedFrames"],
        "fixedSimulationSteps": runtime["fixedSteps"], "replayedActions": runtime["replayedActions"],
        "wallSeconds": time.monotonic() - started, "countup": countup, "ledger": ledger,
        "ledgerSHA256": digest(ledger_path), "groups": progress[1],
        "localDateRange": [first_date.isoformat(), last_date.isoformat()], "creditDates": credit_dates,
    }
    save_report(output / "verification.json", report)
    return report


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


def work_reward_rules(room):
    script = (room.parent / "assets/pomodoro.lua").read_text(encoding="utf-8")
    config, = re.findall(r"^work_reward_config = \{\n(.*?)\n\}", script, re.MULTILINE | re.DOTALL)
    thresholds, = re.findall(r"levelThresholds = \{([\d, ]+)\}", config)
    rate_fields = r" = \{maxHours = (\d+), minutes = (\d+), perBlock = (\d+)\}"

    def rule(name):
        (hours, minutes, reward), = re.findall(name + rate_fields, config)
        return int(hours) * 3600, int(reward) / (int(minutes) * 60)

    return [int(field) for field in thresholds.split(",")], rule("exp"), rule("points")


def ledger_days(ledger):
    return {(year, day): value for year, days in ledger[1] for day, value in days} if ledger else {}


def verify_credit_dates(before, after, seconds, first_date, last_date):
    previous, current = ledger_days(before), ledger_days(after)
    assert previous.keys() <= current.keys()
    changes = []
    for (year, day), value in current.items():
        credited = value - previous.get((year, day), 0)
        if not credited:
            continue
        recorded = date(int(year), int(day[:2]), int(day[2:]))
        assert credited > 0 and first_date <= recorded <= last_date, (recorded, credited)
        changes.append({"date": recorded.isoformat(), "gameSeconds": credited})
    assert changes and math.isclose(sum(entry["gameSeconds"] for entry in changes), seconds, abs_tol=1e-7)
    return changes


def advance_chapters(player, room, resources, profile, chapters, destination, output):
    history = slot(profile, "room-unlocks")
    completed = history[1]
    ordered = [chapter["group"] for chapter in chapters]
    assert completed and completed == ordered[:len(completed)]
    pending = chapters[len(completed):ordered.index(destination) + 1]
    assert pending and all(chapter["category"] == 1 for chapter in pending)
    branching = {"Selection", "TutorialSelection", "StartTextLoop"}
    assert all(row["command"] not in branching for chapter in pending for row in chapter["commands"]), (
        "Use the authored choice sequence for a chapter with dialogue options"
    )
    thresholds, (exp_cap, exp_rate), (points_cap, points_rate) = work_reward_rules(room)
    output.mkdir()
    for chapter in pending:
        group = chapter["group"]
        target_level = chapter["unlockLevel"]
        phase = output / group
        phase.mkdir()
        before = slot(profile, "work-calendar")
        level, experience, points = before[2]
        assert before[3] == 0 and level in (target_level - 1, target_level)
        earned = None
        if level < target_level:
            target = thresholds[level - 1]
            seconds = math.ceil((target - experience) / exp_rate + .25)
            assert 0 < seconds < min(exp_cap, points_cap)
            earned = work(player, room, resources, profile, phase / "work", seconds, headless=True)
            settled = earned["settledGameSeconds"]
            after = earned["ledger"]
            new_level, new_experience, new_points = after[2]
            assert new_level == target_level and new_points - points == math.floor(settled * points_rate)
            assert math.isclose(new_experience, experience + settled * exp_rate - target, abs_tol=1e-7)
        read_chapter(player, room, resources, profile, chapters, group, phase / "story")
        save_report(phase / "verification.json", {
            "group": group, "previousLedger": before, "nextLedger": slot(profile, "work-calendar"),
            "work": earned, "story": json.loads((phase / "story/verification.json").read_bytes()),
        })


class WorkCreditDateTests(unittest.TestCase):
    def test_one_settlement_across_a_local_year_boundary(self):
        before = [2, [["2026", [["1231", 45]]]], [4, 0, 0], 0]
        after = [2, [["2026", [["1231", 50]]], ["2027", [["0101", 15]]]], [4, 0, 0], 0]
        self.assertEqual(
            verify_credit_dates(before, after, 20, date(2026, 12, 31), date(2027, 1, 1)),
            [{"date": "2026-12-31", "gameSeconds": 5}, {"date": "2027-01-01", "gameSeconds": 15}],
        )

    def test_rejects_credit_outside_the_player_session(self):
        before = [2, [], [4, 0, 0], 0]
        after = [2, [["2026", [["1204", 20]]]], [4, 0, 0], 0]
        with self.assertRaises(AssertionError):
            verify_credit_dates(before, after, 20, date(2026, 12, 5), date(2026, 12, 5))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "room", "resources", "profile", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    choice = parser.add_mutually_exclusive_group(required=True)
    choice.add_argument("--chapters", type=Path)
    choice.add_argument("--work-seconds", type=float)
    chapters_action = parser.add_mutually_exclusive_group()
    chapters_action.add_argument("--chapter")
    chapters_action.add_argument("--through", help="earn and read each main chapter through this group")
    parser.add_argument("--headless", action="store_true", help="use the offscreen Player for work settlement")
    args = parser.parse_args()
    if (args.chapter or args.through) and not args.chapters:
        parser.error("--chapter and --through require --chapters")
    if args.headless and args.work_seconds is None:
        parser.error("--headless requires --work-seconds")
    paths = [getattr(args, name).resolve() for name in ("player", "room", "resources", "profile")]
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(paths[2])
    if args.chapters:
        chapters = json.loads(args.chapters.read_bytes())["chapters"]
        if args.through:
            advance_chapters(*paths, chapters, args.through, args.output.resolve())
        elif args.chapter:
            read_chapter(*paths, chapters, args.chapter, args.output.resolve())
        else:
            tutorial(*paths, chapters, args.output.resolve())
    else:
        work(*paths, args.output.resolve(), args.work_seconds, args.headless)
