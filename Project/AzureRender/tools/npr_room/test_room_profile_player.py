"""Replay a Room profile through native input and a separate cold start."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil

from test_audio_gain import process_image, query_state, state_at, write_json
from test_notes_player import playing
from test_room_window_player import physical_client_pixels
from test_story_player import slot, wait_for_slot


WRITE_SIZE = (1280, 800)
COLD_SIZE = (1920, 1080)
TIMER_MODE = [1, 1]
CHAPTER = "harbor-lights"
NOTE_TITLE = "港边观察"
NOTE_BODY = "检查窗边并记录灯光"
LIST_TITLE = "房间巡检"
TASK_TEXT = "检查桌面"
DUE_DATE = "2028-02-29"
RESTORED = " 已复核"


def copy_project(project, directory, warm_cache):
    shutil.copytree(project.parent / "assets", directory / "assets",
                    ignore=shutil.ignore_patterns(".azure"))
    entry = directory / project.name
    shutil.copyfile(project, entry)
    cache_directory = directory / ".azure/cache/vulkan"
    cache_directory.mkdir(parents=True)
    shutil.copyfile(warm_cache, cache_directory / warm_cache.name)
    return entry


def replay(player, project, resources, output, warm_cache):
    if not (player.parent.parent / "share/AzureRender/runtime-build.json").is_file():
        raise ValueError("Use a Player installation layout for the isolated cache")
    output.mkdir()
    entry = copy_project(project, output / "room", warm_cache)
    profile = output / "profile"
    seeded, reopened = {}, {}

    def ready(session, extent):
        def capture(window, call):
            state_at(session, extent)(window, call)
            assert process_image(window.pid).samefile(player)
            framebuffer = json.loads(call("query", name="render.sampling"))["outputExtent"]
            assert framebuffer == list(extent), framebuffer
            state = query_state(call)
            assert state["levelReference"] == "assets:/room.azurelevel" and not state["loadError"], state
            session.update(framebuffer=framebuffer, revision=state["levelRevision"])
        return capture

    def options(extent):
        return ("--width", str(extent[0]), "--height", str(extent[1]), "--fixed-frame-step")

    def advance(session, frames):
        for offset in range(0, frames, 12):
            session["call"]("wait-frames", frames=min(12, frames - offset))

    def timer_checkpoint(click, session, prior_seconds):
        click("timer-toggle-button")
        advance(session, 76)
        click("timer-toggle-button")
        return wait_for_slot(profile, "countup-session",
                             lambda value: value[0] == 1 and value[1] >= 1 and value[2] == prior_seconds, 8)

    def branch(click, session, option):
        click("opening-story-auto", wait=8)
        click(f"opening-story-option-{option}", wait=15)
        advance(session, 58)
        click("opening-story-next", wait=8)

    with physical_client_pixels(), playing(player, entry, resources, profile, output / "write",
                                          on_ready=ready(seeded, WRITE_SIZE),
                                          player_args=options(WRITE_SIZE)) as (click, press, type_text, _):
        for name in ("notes", "todo", "timer-mode", "countup-session", "room-unlocks"):
            assert slot(profile, name) is None, name

        click("timer-mode-button")
        assert slot(profile, "timer-mode") == TIMER_MODE
        paused = timer_checkpoint(click, seeded, 0)

        click("notes-toggle")
        click("note-title")
        press(269)
        for _ in "New Page":
            press(259)
        type_text(NOTE_TITLE)
        click("note-text")
        type_text(NOTE_BODY)
        click("note-save")
        click("notes-toggle")
        assert slot(profile, "notes") == [1, 2, [[1, NOTE_TITLE, NOTE_BODY]]]

        click("todo-toggle")
        click("todo-list-title")
        type_text(LIST_TITLE)
        click("todo-task-new")
        click("todo-task-text")
        type_text(TASK_TEXT)
        click("todo-task-due")
        type_text(DUE_DATE)
        click("todo-save")
        click("todo-task-complete")
        click("todo-toggle")
        todo = slot(profile, "todo")
        timestamp = todo[2][0][2][0][2]
        assert timestamp.isdigit() and len(timestamp) == 14, todo
        assert todo == [1, 3, [[1, LIST_TITLE, [[2, TASK_TEXT, timestamp, DUE_DATE]]]]], todo

        click("opening-story-start")
        branch(click, seeded, 2)
        story = wait_for_slot(profile, "room-unlocks", lambda value: value[1] == [CHAPTER], 8)
        seeded["audioStarts"] = query_state(seeded["call"])["audioStarts"]

    write_json(output / "seed-profile.json", {"timer": paused, "story": story, "todo": todo,
                                             "notes": slot(profile, "notes")})
    with physical_client_pixels(), playing(player, entry, resources, profile, output / "cold",
                                          on_ready=ready(reopened, COLD_SIZE),
                                          player_args=options(COLD_SIZE)) as (click, press, type_text, _):
        assert reopened["pid"] != seeded["pid"]
        assert slot(profile, "timer-mode") == TIMER_MODE and slot(profile, "room-unlocks") == story
        cold_timer = wait_for_slot(profile, "countup-session", lambda value: value == [1, 0, paused[1]], 8)
        new_checkpoint = timer_checkpoint(click, reopened, paused[1])

        click("notes-toggle")
        click("note-text")
        press(269)
        type_text(RESTORED)
        click("note-save")
        click("notes-toggle")
        note = slot(profile, "notes")
        assert note == [1, 2, [[1, NOTE_TITLE, NOTE_BODY + RESTORED]]], note

        click("todo-toggle")
        click("todo-task-text")
        press(269)
        type_text(RESTORED)
        click("todo-save")
        click("todo-toggle")
        updated_todo = slot(profile, "todo")
        assert updated_todo == [1, 3, [[1, LIST_TITLE, [[2, TASK_TEXT + RESTORED, timestamp, DUE_DATE]]]]], updated_todo

        click("opening-story-log", wait=8)
        click("opening-story-replay-1", wait=8)
        branch(click, reopened, 1)
        click("opening-story-log", wait=8)
        assert slot(profile, "room-unlocks") == story
        reopened["audioStarts"] = query_state(reopened["call"])["audioStarts"]

    expected_payload = warm_cache.stat().st_size - 52
    visits = ["asset-load", "entry", "transition", "room"]
    for phase in ("write", "cold"):
        stderr = (output / phase / "stderr.log").read_text(encoding="utf-8")
        assert f"Pipeline cache loaded: bytes={expected_payload}, state=loaded" in stderr
        assert [line.rsplit(": ", 1)[-1] for line in stderr.splitlines() if "Level committed: " in line] == visits
    for session in (seeded, reopened):
        del session["call"]
    with player.open("rb") as program:
        digest = hashlib.file_digest(program, "sha256").hexdigest()
    proof = {"playerSHA256": digest, "visited": visits, "write": seeded, "cold": reopened,
             "timer": {"mode": TIMER_MODE, "saved": paused, "restored": cold_timer, "newCheckpoint": new_checkpoint},
             "notes": note, "todo": updated_todo, "story": {"completion": story, "choices": [2, 1]},
             "warmCachePayloadBytes": expected_payload, "cleanExits": 2}
    write_json(output / "profile-replay.json", proof)
    return proof


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("player", "project", "resource-root", "output", "warm-cache"):
        parser.add_argument("--" + argument, required=True, type=Path)
    args = parser.parse_args()
    proof = replay(args.player.resolve(), args.project.resolve(), args.resource_root.resolve(),
                   args.output.resolve(), args.warm_cache.resolve())
    print(json.dumps(proof, ensure_ascii=True))
