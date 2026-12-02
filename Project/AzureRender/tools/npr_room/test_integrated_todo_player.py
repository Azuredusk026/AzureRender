"""Replay a draft through the integrated room's actual Player and save slot."""

import argparse
import json
from pathlib import Path

from test_notes_player import playing
from test_original_music_player import digest, write
from test_todo_player import stored
from test_unlock_room_player import save


def verify(player, project, resources, output):
    output.mkdir()
    profile = output / "profile"
    save(profile, project, "room-unlocks", [1, ["tutorial_01", "main_01"], [], []])
    initial = [1, 3, [[1, "", [[2, "", "", ""]]]]]
    save(profile, project, "todo", initial)
    slot, = profile.glob("project-*/save-todo.json")

    with playing(player, project, resources, profile, output / "draft") as (click, _, text, capture):
        click("todo-toggle", wait=8)
        click("todo-list-title")
        text("项目计划")
        click("todo-task-text")
        text("核对交付")
        click("todo-task-due")
        text("2028-02-29")
        assert stored(profile) == initial, "The draft was submitted before window close"
        capture("draft.png")

    submitted = stored(profile)
    assert submitted == [1, 3, [[1, "项目计划", [[2, "核对交付", "", "2028-02-29"]]]]], (
        "Window close lost the task draft", submitted)

    with playing(player, project, resources, profile, output / "reopen") as (click, press, text, capture):
        click("todo-toggle", wait=8)
        capture("reopened.png")
        click("todo-task-text")
        press(269)
        text(" 已复核")

    restored = stored(profile)
    assert restored[2][0][2][0] == [2, "核对交付 已复核", "", "2028-02-29"], restored

    saved_bytes = slot.read_bytes()
    for phase, future in (
        ("future-payload", b'{"schemaVersion":1,"payload":[2,["future data"]]}'),
        ("future-envelope", b'{"schemaVersion":2,"payload":["future envelope"]}'),
    ):
        slot.write_bytes(saved_bytes)
        with playing(player, project, resources, profile, output / phase) as (click, press, text, _):
            click("todo-toggle", wait=8)
            click("todo-task-text")
            press(269)
            text(" rejected")
            slot.write_bytes(future)
        assert slot.read_bytes() == future, ("Exit overwrote a newer save", phase)

    assets = project.parent / "assets"
    inputs = [project, assets / "room.azurelevel", assets / "timer.rml",
              assets / "todo.lua", assets / "todo.lua.azmeta"]
    report = {
        "playerSHA256": digest(player),
        "inputsSHA256": {path.relative_to(project.parent).as_posix(): digest(path) for path in inputs},
        "independentPlayers": 4,
        "cleanAllocatorExits": 4,
        "firstExit": submitted,
        "secondExit": restored,
        "preservedFuturePayload": True,
        "preservedFutureEnvelope": True,
        "capturesSHA256": {name: digest(output / name) for name in ("draft/draft.png", "reopen/reopened.png")},
    }
    write(output / "verification.json", report)
    print(json.dumps(report))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "project", "resources", "output"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    verify(args.player, args.project, args.resources, args.output)
