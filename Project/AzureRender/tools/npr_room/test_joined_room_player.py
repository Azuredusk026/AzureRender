"""Replay the joint Room and application at the three supported resolutions."""

import argparse
from datetime import date, timedelta
import json
import math
from pathlib import Path
import re
import time

from tools.npr_room.reference_inventory import digest
from tools.npr_room.test_mainline_timer_player import PREFIX, save_report, slot, wait_for_slot
from test_audio_gain import process_image
from test_music_room_player import opened_tracks
from test_notes_player import playing
from test_room_profile_player import KEYBOARD_LAYOUTS, profile_hashes, calendar_seconds, physical_client_pixels
from test_story_player import opened_voice
from tools.npr_room.verify_native_mainline import ENDING_CUE, ENDING_TRACK


SCENES = ["boot", "asset-load", "entry", "transition", "room"]
PERSISTENT = ("notes", "todo", "room-window-selection", "room-sky", "work-calendar",
              "timer-mode", "countup-session", "room-unlocks")
COVERAGE = ("startupAndLoadedAnimators", "environment", "notesAndTasks", "timingAndCalendar",
            "earnedMusic", "chapterReplay")


def wait_for(predicate, timeout=12):
    deadline = time.monotonic() + timeout
    while True:
        value = predicate()
        if value:
            return value
        assert time.monotonic() < deadline, "The native result did not arrive"
        time.sleep(.12)


def ledger_delta(before, after):
    return calendar_seconds(after) - calendar_seconds(before)


def snapshot(profile):
    return {name: slot(profile, name) for name in PERSISTENT}


def start_scene_order(project, logs):
    startup = json.loads(project.read_bytes())["startupScene"]
    assert startup == "assets:/boot.azurelevel"
    log = (logs / "stderr.log").read_text(encoding="utf-8")
    commits = re.findall(r"Level committed: ([\w-]+)", log)
    assert commits[:4] == SCENES[1:], commits
    return [SCENES[0], *commits[:4]]


def record_layout(player, project, resources, profile, story, phase, extent, index, earlier, report,
                  *, story_probe=None, pacing=None, countup_frames=36, activity_label=None, capture_idle=False):
    checks = report["checks"]
    before = snapshot(profile)
    assert before == earlier, "A native cold-start profile changed before opening"
    report["coldBefore"] = before
    session = {}

    def ready(window, call):
        session["call"] = call
        session["window"] = window
        native = json.loads(call("query", name="render.sampling"))["outputExtent"]
        assert native == list(extent) and list(window.extent()) == list(extent), (native, extent)
        assert process_image(window.pid).samefile(player)
        report["pid"] = window.pid
        report["framebuffer"] = native
        report["coldAtRoom"] = snapshot(profile)
        assert report["coldAtRoom"] == before, "Opening the Room changed the persisted checkpoint"

    def verified(name, action):
        checks[name] = {"status": "running"}
        try:
            value = action()
        except (AssertionError, KeyError, OSError, ValueError, RuntimeError) as failure:
            checks[name] = {"status": "failed", "reason": str(failure)}
            raise
        checks[name] = {"status": "passed", "result": value}
        return value

    fixed_default = ("--fixed-frame-step", "--capture-fps", "4")
    options = ("--width", str(extent[0]), "--height", str(extent[1]),
               "--set", "runtime.maxFrameRate=60", *(fixed_default if pacing is None else pacing))
    with physical_client_pixels(), playing(player, project, resources, profile, phase, on_ready=ready,
                 player_args=options) as (click, press, enter_text, capture):
        call = session["call"]

        def game_state():
            return json.loads(call("query", name="game.state"))

        def ready_geometry():
            state = game_state()
            anim = [row for row in state["animations"] if row["node"].startswith("heroine-")]
            assert anim and state["levelReference"] == "assets:/room.azurelevel"
            result = dict(scenes=start_scene_order(project, phase), heroineAnimations=anim)
            if capture_idle:
                result["image"] = digest(capture("full-room-idle.png"))
            return result

        verified("startupAndLoadedAnimators", ready_geometry)

        def environment():
            previous = slot(profile, "room-window-selection")
            click("ambient-toggle", wait=5)
            click("room-cycle-window-menu", wait=3)
            chosen = wait_for_slot(profile, "room-window-selection", lambda row: row != previous, 10)
            default_window = [1, "room-default"]
            if chosen == default_window:
                click("room-cycle-window-menu", wait=3)
                chosen = wait_for_slot(profile, "room-window-selection", lambda row: row != default_window, 10)
            assert chosen[0] == 1 and chosen[1].startswith("reference-window-")
            old_sky = slot(profile, "room-sky")
            click("window-time-switch", wait=3)
            new_sky = wait_for_slot(profile, "room-sky", lambda row: row != old_sky, 10)
            photo = capture("environment.png")
            click("ambient-toggle")
            return dict(window=chosen, sky=new_sky, image=digest(photo))

        verified("environment", environment)

        def notes_todo():
            label = activity_label or f"Joint {extent[0]}x{extent[1]}"
            today = date.today()
            deadline = (today + timedelta(days=1)).isoformat()
            click("notes-toggle")
            click("note-text")
            press(269)  # GLFW_KEY_END
            enter_text(label)
            click("note-save")
            note = wait_for_slot(profile, "notes", lambda row: label in str(row), 10)
            click("notes-toggle")
            click("todo-toggle")
            if slot(profile, "todo") is None:
                click("todo-list-title")
                enter_text("Joint acceptance")
            click("todo-task-new")
            click("todo-task-text")
            enter_text(label)
            click("todo-task-due")
            enter_text(deadline)
            click("todo-save")
            click("todo-task-complete")
            tasks = wait_for_slot(profile, "todo", lambda row: any(
                task[1] == label and isinstance(task[2], str) and len(task[2]) == 14
                and task[2].startswith(today.strftime("%Y%m%d")) and task[3] == deadline
                for _, _, items in row[2] for task in items
            ), 10)
            click("todo-toggle")
            return dict(notePayload=note, todoPayload=tasks)

        verified("notesAndTasks", notes_todo)

        def timing():
            ledger = slot(profile, "work-calendar")
            if index == 1:
                if slot(profile, "timer-mode") == [1, 1]:
                    click("timer-mode-button")
                mode = wait_for_slot(profile, "timer-mode", lambda value: value == [1, 0], 8)
                # The ordinary keyboard bindings reduce the authored default work and break lengths.
                call("input", domain="game", event={"action": "focus", "focused": True})
                current = slot(profile, "pomodoro-settings") or [1, 25, 5, 2]
                for key, field in ((88, 1), (78, 2)):
                    for _ in range(current[field] - 1):
                        press(key, "game")
                wait_for_slot(profile, "pomodoro-settings", lambda row: row == [1, 1, 1, 2], 8)
                click("timer-toggle-button")
                finished = wait_for_slot(profile, "work-calendar", lambda row: row[3] == 0
                                         and math.isclose(ledger_delta(ledger, row), 120, abs_tol=.2), 90)
                assert finished[2][2] - ledger[2][2] == 20, (ledger[2], finished[2])
            else:
                if slot(profile, "timer-mode") != [1, 1]:
                    click("timer-mode-button")
                mode = wait_for_slot(profile, "timer-mode", lambda value: value == [1, 1], 8)
                click("timer-toggle-button")
                timeout = 10000 if countup_frames == 36 else 16000
                call("wait-frames", frames=countup_frames, timeoutMs=timeout)
                click("timer-end-button")
                finished = wait_for_slot(profile, "work-calendar", lambda row: row[3] == 0
                                         and ledger_delta(ledger, row) > 3, 10)
            click("timer-stats")
            click("calendar-prev-month")
            earlier_calendar = digest(capture("calendar-previous.png"))
            click("calendar-next-month")
            current_calendar = digest(capture("calendar-current.png"))
            click("timer-stats")
            assert earlier_calendar != current_calendar
            return dict(mode=mode, gameSeconds=ledger_delta(ledger, finished), points=[ledger[2][2], finished[2][2]],
                        calendarViews=[earlier_calendar, current_calendar], ledger=finished)

        verified("timingAndCalendar", timing)

        def music():
            click("music-toggle")
            click("music-list")
            for _ in range(7):
                click("music-page-next")
            page = digest(capture("music-page-eight.png"))
            click("music-page-prev")
            click("music-page-prev")
            before = game_state()["audioStarts"]
            click("music-select-5", wait=5)
            wait_for(lambda: ENDING_TRACK in opened_tracks(phase))
            later = game_state()["audioStarts"]
            assert later == before + 1, (before, later)
            tracks = opened_tracks(phase)
            assert tracks.count(ENDING_TRACK) == 1 and Path(ENDING_CUE).stem not in tracks, tracks
            song = digest(capture("music-chapter-reward.png"))
            click("music-toggle")
            return dict(playback=[before, later], audioStream=ENDING_TRACK, screenshots=[page, song])

        verified("earnedMusic", music)

        def story_replay():
            if story_probe is not None:
                return story_probe(call, click, press, capture)
            indices = (2, 15, 33)
            entry = indices[index]
            chapter = story[entry - 1]
            voice_files = {Path(row["asset"]).name for row in chapter["commands"] if row.get("audioGuid")}
            click(PREFIX + "log", wait=8)
            for _ in range((entry - 1) // 6):
                click(PREFIX + "log-next", wait=3)
            click(PREFIX + f"replay-{entry}", wait=5)
            played = wait_for(lambda: sorted(voice_files.intersection(opened_voice(phase))), 30)
            assert slot(profile, "room-unlocks") == before["room-unlocks"]
            image = digest(capture("chapter-replay.png"))
            anim = [row for row in game_state()["animations"] if row["node"].startswith("heroine-")]
            return dict(group=chapter["group"], decoded=played, heroineAnimations=anim, screenshot=image)

        verified("chapterReplay", story_replay)
    report["after"] = snapshot(profile)
    report["cleanExit"] = True
    return report


def verify_final_cold(player, project, resources, profile, directory, expected):
    result = {}

    def ready(window, call):
        assert process_image(window.pid).samefile(player)
        extent = json.loads(call("query", name="render.sampling"))["outputExtent"]
        assert extent == window.extent() == [1920, 1080]
        assert snapshot(profile) == expected
        result.update(pid=window.pid, extent=extent, scenes=start_scene_order(project, directory))

    beginning = profile_hashes(profile)
    with physical_client_pixels(), playing(player, project, resources, profile, directory, on_ready=ready,
                                          player_args=("--width", "1920", "--height", "1080")):
        assert snapshot(profile) == expected and profile_hashes(profile) == beginning
    assert snapshot(profile) == expected and profile_hashes(profile) == beginning
    result.update(cleanExit=True, unchangedSaveSHA256=beginning)
    return result


def run(directory, selected, attempt):
    player = directory / "runtime/bin/AzurePlayer.exe"
    project = directory / "room/project.azureproject"
    resources = directory / "resources"
    profile = directory / "profile"
    source_checks = profile_hashes(profile)
    story = json.loads((directory / "chapters.json").read_bytes())["chapters"]
    results = []
    previous = snapshot(profile)
    assert len(previous["room-unlocks"][1]) == 33
    for index, extent in enumerate(KEYBOARD_LAYOUTS):
        if extent[1] not in selected:
            continue
        phase = directory / f"{attempt}-{extent[0]}x{extent[1]}"
        result = {"extent": list(extent), "checks": {item: {"status": "pending"} for item in COVERAGE}}
        try:
            record_layout(player, project, resources, profile, story, phase, extent, index, previous, result)
        except (AssertionError, ValueError, RuntimeError, TimeoutError) as failure:
            for test in result["checks"].values():
                if test["status"] == "pending":
                    test["status"] = "not-run"
            result.update(failure=str(failure), cleanExit=False)
        previous = snapshot(profile)
        results.append(result)
        save_report(directory / f"{attempt}-layout-{extent[1]}.json", result)
    report = {
        "layouts": results, "startingSaveSHA256": source_checks, "finalSaveSHA256": profile_hashes(profile),
        "playerSHA256": digest(player),
    }
    if len(selected) == len(KEYBOARD_LAYOUTS) and all(row["cleanExit"] for row in results):
        report["finalCold"] = verify_final_cold(player, project, resources, profile,
                                              directory / f"{attempt}-final-cold", previous)
    save_report(directory / f"{attempt}-joint-three-resolution.json", report)
    assert all(row["cleanExit"] for row in results), [row.get("failure") for row in results]
    assert len({row["pid"] for row in results}) == len(selected)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--managed", type=Path, required=True)
    parser.add_argument("--layout", nargs="+", type=int, choices=[720, 800, 1080], default=[720, 800, 1080])
    parser.add_argument("--attempt", default="initial")
    args = parser.parse_args()
    if re.fullmatch(r"[a-zA-Z0-9-]+", args.attempt) is None:
        parser.error("use a portable attempt name")
    run(args.managed.resolve(), set(args.layout), args.attempt)
