"""Replay a Room profile through native input and a separate cold start."""

import argparse
import ctypes
from ctypes import wintypes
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


KEYBOARD_LAYOUTS = ((1280, 720), (1280, 800), (1920, 1080))
TAB, ENTER, BACKSPACE, END, MODE = 0x09, 0x0D, 0x08, 0x23, 0x4D


def native_key(window, call, key):
    user = window.user
    scan = (user.MapVirtualKeyW(key, 0) & 0xff) << 16
    if key == END:
        scan |= 1 << 24
    assert user.PostMessageW(window.handle, 0x0100, key, scan | 1)
    call("wait-frames", frames=4)
    assert user.PostMessageW(window.handle, 0x0101, key, scan | 0xc0000001)
    call("wait-frames", frames=4)


def native_text(window, call, value):
    for character in value:
        assert window.user.PostMessageW(window.handle, 0x0102, ord(character), 1)
    call("wait-frames", frames=3)


def activate_window(window, call):
    user = window.user
    user.GetForegroundWindow.restype = wintypes.HWND
    user.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
    user.BringWindowToTop.argtypes = [wintypes.HWND]
    user.SetForegroundWindow.argtypes = [wintypes.HWND]
    user.SetActiveWindow.argtypes = [wintypes.HWND]
    user.SetFocus.argtypes = [wintypes.HWND]
    foreground = user.GetForegroundWindow()
    caller = ctypes.WinDLL("kernel32").GetCurrentThreadId()
    threads = {user.GetWindowThreadProcessId(hwnd, None) for hwnd in (foreground, window.handle) if hwnd}
    attached = [thread for thread in threads if thread != caller and user.AttachThreadInput(caller, thread, True)]
    try:
        user.ShowWindow(window.handle, 5)
        user.BringWindowToTop(window.handle)
        user.SetForegroundWindow(window.handle)
        user.SetActiveWindow(window.handle)
        user.SetFocus(window.handle)
    finally:
        for thread in reversed(attached):
            user.AttachThreadInput(caller, thread, False)
    call("wait-frames", frames=7)


def focus_room(window, call):
    user = window.user
    user.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    width, height = window.extent()
    client = (width // 2, height // 2)
    screen = wintypes.POINT(*client)
    assert user.ClientToScreen(window.handle, ctypes.byref(screen))
    assert user.SetCursorPos(screen.x, screen.y)
    position = client[0] | (client[1] << 16)
    assert user.PostMessageW(window.handle, 0x0201, 1, position)
    call("wait-frames", frames=3)
    assert user.PostMessageW(window.handle, 0x0202, 0, position)
    call("wait-frames", frames=4)


def replay_three_keyboard(player, project, resources, output, warm_cache):
    if not (player.parent.parent / "share/AzureRender/runtime-build.json").is_file():
        raise ValueError("Use a Player installation layout for the isolated cache")
    output.mkdir()
    entry = copy_project(project, output / "room", warm_cache)
    profile = output / "profile"
    cache = entry.parent / ".azure/cache/vulkan" / warm_cache.name
    saved_note = saved_todo = saved_mode = saved_timer = None
    expected_note, expected_task = "", ""
    sessions = []
    user = ctypes.WinDLL("user32", use_last_error=True)
    cursor = wintypes.POINT()
    assert user.GetCursorPos(ctypes.byref(cursor))

    try:
        for index, dimensions in enumerate(KEYBOARD_LAYOUTS):
            extent = list(dimensions)
            phase = output / f"{extent[0]}x{extent[1]}"
            session = {}
            cache_payload = cache.stat().st_size - 52

            def ready(window, call):
                state_at(session, dimensions)(window, call)
                assert process_image(window.pid).samefile(player)
                session["framebuffer"] = json.loads(call("query", name="render.sampling"))["outputExtent"]
                assert session["framebuffer"] == extent
                session["window"] = window
                activate_window(window, call)

            options = ("--width", str(extent[0]), "--height", str(extent[1]), "--fixed-frame-step")
            with physical_client_pixels(), playing(player, entry, resources, profile, phase,
                                                  on_ready=ready, player_args=options) as (click, *_):
                window, call = session["window"], session["call"]
                restored = {name: slot(profile, name) for name in ("notes", "todo", "timer-mode", "countup-session")}
                assert tuple(restored.values()) == (saved_note, saved_todo, saved_mode, saved_timer), restored

                click("notes-toggle")
                if index == 0:
                    click("note-title")
                    native_key(window, call, END)
                    for _ in "New Page":
                        native_key(window, call, BACKSPACE)
                    native_text(window, call, NOTE_TITLE)
                click("note-text")
                native_key(window, call, END)
                suffix = NOTE_BODY if index == 0 else f" 第{index + 1}档"
                native_text(window, call, suffix)
                expected_note += suffix
                click("note-save")
                click("notes-toggle")
                saved_note = [1, 2, [[1, NOTE_TITLE, expected_note]]]
                assert slot(profile, "notes") == saved_note

                click("todo-toggle")
                if index == 0:
                    click("todo-list-title")
                    native_text(window, call, LIST_TITLE)
                    click("todo-task-new")
                click("todo-task-text")
                native_key(window, call, END)
                suffix = TASK_TEXT if index == 0 else f" 第{index + 1}档"
                native_text(window, call, suffix)
                expected_task += suffix
                native_key(window, call, TAB)
                if index == 0:
                    native_text(window, call, DUE_DATE)
                click("todo-save")
                before = slot(profile, "todo")
                prior_stamp = before[2][0][2][0][2]
                assert before == [1, 3, [[1, LIST_TITLE, [[2, expected_task, prior_stamp, DUE_DATE]]]]], before
                click("todo-task-due")
                for _ in range(3):
                    native_key(window, call, TAB)
                native_key(window, call, ENTER)
                after = slot(profile, "todo")
                stamp = after[2][0][2][0][2]
                assert bool(stamp) != bool(prior_stamp), "Native Tab and Enter must toggle task completion"
                assert not stamp or (stamp.isdigit() and len(stamp) == 14), after
                saved_todo = [1, 3, [[1, LIST_TITLE, [[2, expected_task, stamp, DUE_DATE]]]]]
                assert after == saved_todo
                click("todo-toggle")

                focus_room(window, call)
                native_key(window, call, MODE)
                saved_mode = [1, 1 if index != 1 else 0]
                wait_for_slot(profile, "timer-mode", lambda value: value == saved_mode, 8)
                click("timer-toggle-button")
                call("wait-frames", frames=76)
                click("timer-toggle-button")
                click("timer-end-button")
                if saved_mode[1] == 1:
                    saved_timer = wait_for_slot(profile, "countup-session",
                                                lambda value: value[1] == 0 and value[2] >= 1, 8)
                else:
                    assert slot(profile, "countup-session") == saved_timer
                assert query_state(call)["levelReference"] == "assets:/room.azurelevel"
            log = (phase / "stderr.log").read_text(encoding="utf-8")
            assert f"Pipeline cache loaded: bytes={cache_payload}, state=loaded" in log
            sessions.append({"pid": session["pid"], "client": extent, "framebuffer": session["framebuffer"],
                             "restored": restored, "notes": saved_note, "todo": saved_todo, "timerMode": saved_mode,
                             "countupSession": saved_timer, "cachePayloadBytes": cache_payload, "cleanExit": True})
            write_json(output / "keyboard-progress.json", sessions)
    finally:
        user.SetCursorPos(cursor.x, cursor.y)

    assert len({row["pid"] for row in sessions}) == 3
    with player.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    result = {"playerSHA256": digest, "keyboardRoute": "Win32 window messages to GLFW and production RmlUi",
              "layouts": sessions, "cleanExits": 3}
    write_json(output / "keyboard-replay.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("player", "project", "resource-root", "output", "warm-cache"):
        parser.add_argument("--" + argument, required=True, type=Path)
    parser.add_argument("--three-keyboard", action="store_true", help="Replay native keyboard input across three window sizes")
    args = parser.parse_args()
    run = replay_three_keyboard if args.three_keyboard else replay
    proof = run(args.player.resolve(), args.project.resolve(), args.resource_root.resolve(),
                args.output.resolve(), args.warm_cache.resolve())
    print(json.dumps(proof, ensure_ascii=True))
