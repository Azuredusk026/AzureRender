"""Replay a Room profile through native input and a separate cold start."""

import argparse
import ctypes
from ctypes import wintypes
import hashlib
import json
import math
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


POMODORO_RATE = 20
POMODORO_SETTINGS = [1, 1, 1, 2]


def profile_hashes(profile):
    records = {}
    for path in profile.glob("project-*/save-*.json"):
        with path.open("rb") as stream:
            records[path.name] = hashlib.file_digest(stream, "sha256").hexdigest()
    return records


def calendar_seconds(calendar):
    return sum(seconds for _, days in calendar[1] for _, seconds in days)


def replay_pomodoro_cycle(player, project, resources, output, warm_cache, seed_profile):
    if not (player.parent.parent / "share/AzureRender/runtime-build.json").is_file():
        raise ValueError("Use a Player installation layout for the isolated cache")
    output.mkdir()
    entry = copy_project(project, output / "room", warm_cache)
    profile = output / "profile"
    shutil.copytree(seed_profile, profile, ignore=shutil.ignore_patterns(".save-*.lock"))
    project_id = json.loads(project.read_bytes())["id"]
    assert [folder.name for folder in profile.glob("project-*")] == ["project-" + project_id.encode().hex()]
    original = profile_hashes(seed_profile)
    assert original and profile_hashes(profile) == original
    assert slot(profile, "pomodoro-settings") is None
    assert slot(profile, "timer-mode") == [1, 1]
    original_timer = slot(profile, "countup-session")
    original_calendar = slot(profile, "work-calendar")
    assert original_calendar[0] == 2 and original_calendar[3] == 0
    initial_seconds = calendar_seconds(original_calendar)
    initial_points = original_calendar[2][2]
    expected_states = []
    cache = entry.parent / ".azure/cache/vulkan" / warm_cache.name
    options = ("--fixed-frame-step", "--capture-fps", str(POMODORO_RATE), "--set", "runtime.maxFrameRate=60")
    extent = (1280, 720)
    seeded, reopened = {}, {}

    def ready(control, keyboard=False):
        def capture(window, call):
            state_at(control, extent)(window, call)
            assert process_image(window.pid).samefile(player)
            control["framebuffer"] = json.loads(call("query", name="render.sampling"))["outputExtent"]
            assert control["framebuffer"] == list(extent)
            if keyboard:
                activate_window(window, call)
                focus_room(window, call)
            control["window"] = window
        return capture

    def point(name, call, starts):
        state = query_state(call)
        assert state["audioStarts"] == starts, (name, state["audioStarts"], starts)
        expected_states.append({"stage": name, "frame": state["frame"], "audioStarts": starts})
        return state["frame"]

    def transition(name, call, starts, maximum_frames):
        start_frame = query_state(call)["frame"]
        while True:
            state = query_state(call)
            if state["audioStarts"] >= starts:
                return point(name, call, starts)
            assert state["frame"] - start_frame < maximum_frames, (name, state)
            call("wait-frames", frames=20)

    def settle_input(key, window, call, slot_name, expected):
        native_key(window, call, key)
        wait_for_slot(profile, slot_name, lambda value: value == expected, 8)

    pointer = ctypes.WinDLL("user32", use_last_error=True)
    cursor = wintypes.POINT()
    assert pointer.GetCursorPos(ctypes.byref(cursor))
    first_payload = cache.stat().st_size - 52
    try:
        with physical_client_pixels(), playing(player, entry, resources, profile, output / "cycle",
                                              on_ready=ready(seeded, keyboard=True),
                                              player_args=options) as (click, *_):
            call, window = seeded["call"], seeded["window"]
            settle_input(MODE, window, call, "timer-mode", [1, 0])
            for key, initial, field in ((0x58, 25, 1), (0x4E, 5, 2)):
                for value in range(initial - 1, 0, -1):
                    expected = slot(profile, "pomodoro-settings") or [1, 25, 5, 2]
                    expected[field] = value
                    settle_input(key, window, call, "pomodoro-settings", expected)
            assert slot(profile, "pomodoro-settings") == POMODORO_SETTINGS

            base = query_state(call)["audioStarts"]
            click("timer-toggle-button")
            start = point("focus", call, base + 1)
            call("wait-frames", frames=200, timeoutMs=18000)
            click("timer-toggle-button")
            pause = point("paused", call, base + 2)
            call("wait-frames", frames=300, timeoutMs=18000)
            hold = point("still-paused", call, base + 2)
            assert hold - pause >= 300 and slot(profile, "work-calendar") == original_calendar
            click("timer-toggle-button")
            resume = point("resumed", call, base + 3)
            rest = transition("rest", call, base + 4, 1400)
            first_focus = (pause - start + rest - resume) / POMODORO_RATE
            assert 57 <= first_focus <= 64, first_focus
            rest_calendar = wait_for_slot(profile, "work-calendar",
                                          lambda value: math.isclose(calendar_seconds(value) - initial_seconds,
                                                                    60, abs_tol=.1), 8)
            assert rest_calendar[2][2] == initial_points and math.isclose(rest_calendar[3], 60, abs_tol=.1)

            second_focus = transition("second-focus", call, base + 5, 1300)
            assert 57 <= (second_focus - rest) / POMODORO_RATE <= 63
            assert slot(profile, "work-calendar") == rest_calendar
            finish = transition("finished", call, base + 6, 1300)
            assert 57 <= (finish - second_focus) / POMODORO_RATE <= 63
            settled = wait_for_slot(profile, "work-calendar",
                                    lambda value: value[3] == 0 and value[2][2] == initial_points + 20, 8)
            worked = calendar_seconds(settled) - initial_seconds
            assert math.isclose(worked, 120, abs_tol=.1), settled
            call("wait-frames", frames=30)
            assert slot(profile, "work-calendar") == settled
            point("idle", call, base + 6)
    finally:
        pointer.SetCursorPos(cursor.x, cursor.y)

    saved = profile_hashes(profile)
    for name in ("notes", "todo", "room-first-points", "countup-session"):
        filename = f"save-{name}.json"
        assert saved[filename] == original[filename], filename
    write_json(output / "cycle-progress.json", {"events": expected_states, "settled": settled})
    cold_payload = cache.stat().st_size - 52
    with physical_client_pixels(), playing(player, entry, resources, profile, output / "cold",
                                          on_ready=ready(reopened), player_args=options) as (click, *_):
        assert reopened["pid"] != seeded["pid"]
        assert slot(profile, "timer-mode") == [1, 0]
        assert slot(profile, "pomodoro-settings") == POMODORO_SETTINGS
        assert slot(profile, "countup-session") == original_timer
        assert slot(profile, "work-calendar") == settled and profile_hashes(profile) == saved
        click("timer-stats")
        point("cold-idle", reopened["call"], 0)
    assert profile_hashes(profile) == saved and profile_hashes(seed_profile) == original
    for label, control, cache_payload in (("cycle", seeded, first_payload), ("cold", reopened, cold_payload)):
        stderr = (output / label / "stderr.log").read_text(encoding="utf-8")
        assert f"Pipeline cache loaded: bytes={cache_payload}, state=loaded" in stderr
        for cue in ("timer-start.wav", "timer-pause.wav", "timer-finish.wav"):
            assert any("Decoded source:" in line and line.endswith(cue) for line in stderr.splitlines()), cue
        del control["call"], control["window"]
        control["cachePayloadBytes"] = cache_payload
    with player.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    result = {"playerSHA256": digest, "settings": POMODORO_SETTINGS, "simulationFramesPerSecond": POMODORO_RATE,
              "events": expected_states, "creditedSeconds": worked, "points": [initial_points, settled[2][2]],
              "breakCalendar": rest_calendar, "settled": settled, "seedSHA256": original, "finalSHA256": saved,
              "cycle": seeded, "cold": reopened, "cleanExits": 2}
    write_json(output / "pomodoro-cycle.json", result)
    return result


def replay_story_navigation(player, project, resources, output, warm_cache, seed_profile):
    from test_purchase_room_player import expect_hidden

    if not (player.parent.parent / "share/AzureRender/runtime-build.json").is_file():
        raise ValueError("Use a Player installation layout for the isolated cache")
    output.mkdir()
    entry = copy_project(project, output / "room", warm_cache)
    profile = output / "profile"
    shutil.copytree(seed_profile, profile, ignore=shutil.ignore_patterns(".save-*.lock"))
    project_id = json.loads(project.read_bytes())["id"]
    assert [folder.name for folder in profile.glob("project-*")] == ["project-" + project_id.encode().hex()]
    original = profile_hashes(seed_profile)
    assert original and profile_hashes(profile) == original
    assert slot(profile, "room-unlocks") is None
    assert slot(profile, "timer-mode") == TIMER_MODE
    note = slot(profile, "notes")
    timer = slot(profile, "countup-session")
    cache = entry.parent / ".azure/cache/vulkan" / warm_cache.name
    chapter = [1, [CHAPTER], [], []]
    sessions = []
    ledger_hash, ledger_time = None, None

    def record_ledger():
        path, = profile.glob("project-*/save-room-unlocks.json")
        assert slot(profile, "room-unlocks") == chapter
        return profile_hashes(profile)[path.name], path.stat().st_mtime_ns

    for index, (dimensions, choice) in enumerate(((WRITE_SIZE, 2), (COLD_SIZE, 1))):
        phase = output / ("cold-log" if index else "first-branch")
        control = {}
        expected_cache = cache.stat().st_size - 52

        def ready(window, call):
            state_at(control, dimensions)(window, call)
            assert process_image(window.pid).samefile(player)
            framebuffer = json.loads(call("query", name="render.sampling"))["outputExtent"]
            assert framebuffer == list(dimensions), framebuffer
            control["framebuffer"] = framebuffer
            assert query_state(call)["levelReference"] == "assets:/room.azurelevel"

        options = ("--width", str(dimensions[0]), "--height", str(dimensions[1]), "--fixed-frame-step")
        with physical_client_pixels(), playing(player, entry, resources, profile, phase,
                                              on_ready=ready, player_args=options) as (click, press, type_text, _):
            call = control["call"]
            assert slot(profile, "notes") == note and slot(profile, "countup-session") == timer
            assert slot(profile, "timer-mode") == TIMER_MODE
            initial_audio = query_state(call)["audioStarts"]

            expect_hidden(click, "opening-story-replay-1")
            if index == 0:
                assert slot(profile, "room-unlocks") is None
                expect_hidden(click, "opening-story-log")
                click("opening-story-start")
            else:
                assert record_ledger() == (ledger_hash, ledger_time)
                expect_hidden(click, "opening-story-start")
                click("opening-story-log", wait=8)
                click("opening-story-replay-1", wait=8)
            click("opening-story-auto", wait=8)
            click(f"opening-story-option-{choice}", wait=15)
            call("wait-frames", frames=60)
            click("opening-story-next", wait=8)
            assert wait_for_slot(profile, "room-unlocks", lambda value: value == chapter, 8) == chapter
            click("opening-story-log", wait=8)
            click("opening-story-log")
            expect_hidden(click, "opening-story-replay-1")
            if index == 0:
                ledger_hash, ledger_time = record_ledger()
            else:
                assert record_ledger() == (ledger_hash, ledger_time)
            assert query_state(call)["audioStarts"] == initial_audio

            click("notes-toggle")
            click("note-text")
            press(269)
            suffix = " 码头归来" if choice == 2 else " 瞭望台归来"
            type_text(suffix)
            click("note-save")
            click("notes-toggle")
            note[2][0][2] += suffix
            assert slot(profile, "notes") == note

            click("timer-toggle-button")
            call("wait-frames", frames=136 if index == 0 else 206)
            click("timer-toggle-button")
            previous_seconds = timer[2]
            paused = wait_for_slot(profile, "countup-session",
                                   lambda value: value[0] == 1 and value[1] > previous_seconds, 8)
            click("timer-end-button")
            timer = [1, 0, paused[1]]
            assert slot(profile, "countup-session") == timer
            assert query_state(call)["audioStarts"] == initial_audio + 3
            assert record_ledger() == (ledger_hash, ledger_time)
        stderr = (phase / "stderr.log").read_text(encoding="utf-8")
        assert f"Pipeline cache loaded: bytes={expected_cache}, state=loaded" in stderr
        sessions.append({"pid": control["pid"], "client": control["extent"], "framebuffer": control["framebuffer"],
                         "branch": choice, "chapterLogReplay": bool(index), "roomNotes": note[2][0][2],
                         "roomTimer": timer, "roomTimerCueStarts": 3, "cachePayloadBytes": expected_cache,
                         "cleanExit": True})
        write_json(output / "chapter-progress.json", sessions)

    assert sessions[0]["pid"] != sessions[1]["pid"] and record_ledger() == (ledger_hash, ledger_time)
    assert profile_hashes(seed_profile) == original
    final = profile_hashes(profile)
    for name in ("todo", "room-first-points", "timer-mode"):
        slot_name = f"save-{name}.json"
        assert final[slot_name] == original[slot_name]
    assert "save-room-unlocks.json" not in original
    with player.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    result = {"playerSHA256": digest, "chapterProgress": chapter, "unlockLedgerSHA256": ledger_hash,
              "unlockLedgerWriteTimeNs": ledger_time, "sessions": sessions, "cleanExits": 2,
              "sourceProfileSHA256": original, "finalProfileSHA256": final}
    write_json(output / "story-navigation.json", result)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("player", "project", "resource-root", "output", "warm-cache"):
        parser.add_argument("--" + argument, required=True, type=Path)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--three-keyboard", action="store_true", help="Replay native keyboard input across three window sizes")
    mode.add_argument("--pomodoro-cycle", action="store_true", help="Replay a complete two-round Pomodoro and cold open")
    mode.add_argument("--story-navigation", action="store_true", help="Replay the chapter branches and return to the Room")
    parser.add_argument("--seed-profile", type=Path, help="Seed the selected replay from an existing Room profile")
    args = parser.parse_args()
    launch = tuple(getattr(args, name).resolve() for name in ("player", "project", "resource_root", "output", "warm_cache"))
    if args.pomodoro_cycle or args.story_navigation:
        if args.seed_profile is None:
            parser.error("The selected replay requires --seed-profile")
        run = replay_pomodoro_cycle if args.pomodoro_cycle else replay_story_navigation
        proof = run(*launch, args.seed_profile.resolve())
    else:
        run = replay_three_keyboard if args.three_keyboard else replay
        proof = run(*launch)
    print(json.dumps(proof, ensure_ascii=True))
