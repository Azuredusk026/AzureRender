"""Exercise original synthetic branch targets through the room's normal story UI."""

import argparse
import json
from pathlib import Path

from test_notes_player import playing
from test_story_player import PREFIX, wait_for_slot
from test_story_signal_room_player import entry
from test_unlock_room_player import save
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_language import FIELDS
from tools.npr_room.story_chapters import lua_value


def localized(text):
    return {language: text for language in FIELDS}


def option(text, target):
    return {"command": "Selection", "target": target, "translations": localized(text)}


def probe_program(program):
    chapter = {
        "group": "branch-guard-probe", "category": 1, "episode": 1, "unlockLevel": 0,
        "title": localized("Room branch check"),
        "commands": [
            option("Review route", 5), option("Check unavailable route", 0),
            option("Wait for a route", 6), option("Finish the route", 9),
            {"command": "Jump", "target": 999},
            {"command": "AddTextLoop", "translations": localized("Wait")},
            {"command": "StartTextLoop", "optionStart": 8, "minDelay": .08, "maxDelay": .08, "choiceDelay": .06},
            option("Take the unavailable loop route", -1),
            {"command": "Text", "translations": localized("Done"), "delay": 0, "hold": .15},
        ],
    }
    return replace_chapters(program, [chapter])


def replace_chapters(program, chapters):
    prefix = "local room_story_chapters = "
    lines = program.splitlines(keepends=True)
    candidates = [index for index, line in enumerate(lines) if line.startswith(prefix)]
    assert len(candidates) == 1, "Expected the room story table binding"
    lines[candidates[0]] = prefix + lua_value(chapters) + "\n"
    return "".join(lines)


def replay(player, room, resources, output):
    output.mkdir()
    profile = output / "profile"
    mounted = room / "assets/pomodoro.lua"
    program = probe_program(mounted.read_text(encoding="utf-8"))
    cases = ("direct-jump", "normal-choice", "loop-choice")

    with entry(room, None, program, tag="branch-guard-probe") as (project, level):
        assert json.loads(project.read_bytes())["startupScene"].endswith("-boot.azurelevel")
        save(profile, project, "room-unlocks", [1, [], [], []])
        slot, = profile.glob("project-*/save-room-unlocks.json")
        untouched = slot.read_bytes()
        with playing(player, project, resources, profile, output / "room", level_reference=level) as (click, _, _, capture):
            for number, case in enumerate(cases, 1):
                click(PREFIX + "start", wait=8)
                click(PREFIX + f"option-{number}", wait=8)
                if case == "loop-choice":
                    click(PREFIX + "option-1", wait=10)
                assert slot.read_bytes() == untouched, ("Invalid branch marked the chapter complete", case)
                click("timer-mode-button", wait=8)
                wait_for_slot(profile, "timer-mode", lambda value: value == [1, number % 2], 8)
                capture(case + ".png")

            click(PREFIX + "start", wait=8)
            click(PREFIX + "option-4", wait=8)
            complete = wait_for_slot(profile, "room-unlocks",
                                     lambda value: value == [1, ["branch-guard-probe"], [], []], 12)
            capture("natural-end.png")

    report = {
        "playerSHA256": digest(player), "mountedControllerSHA256": digest(mounted),
        "scriptCases": list(cases), "invalidBranchesPreservedProgress": True,
        "returnedToTimer": True, "naturalRoomEnd": complete, "cleanAllocatorExits": 1,
        "capturesSHA256": {name: digest(output / "room" / f"{name}.png")
                           for name in (*cases, "natural-end")},
    }
    (output / "verification.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(report))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "room", "resources", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    replay(args.player, args.room, args.resources, args.output)
