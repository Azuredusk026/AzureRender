"""Replay the native work-conversation presentation without altering its save contract."""
import argparse
import ctypes
from ctypes import wintypes
import json
from pathlib import Path
import time
from uuid import UUID

import numpy as np
from PIL import Image

from reference_inventory import digest
from test_choice_room_player import checkpoint
from test_notes_player import playing, saved as saved_notes
from test_room_voice_player import opened_voice
from test_unlock_room_player import save
from tools.npr_room.room_ui_project import replace_once, room_copy


NORMAL = [32, 55, 50]
FOCUS = [58, 98, 83]
HOVER = [45, 76, 66]


def key(window, call, code):
    # Win32 sets the extended bit on the separate cursor-key cluster.
    extended = 0x01000000 if code in (0x26, 0x28) else 0
    assert window.user.PostMessageW(window.handle, 0x0100, code, extended | 1)
    call("wait-frames", frames=5)
    assert window.user.PostMessageW(window.handle, 0x0101, code, extended | 0xc0000001)
    call("wait-frames", frames=5)


def bands(path):
    with Image.open(path) as image:
        pixels = np.asarray(image.convert("RGB"))
    assert pixels.shape == (720, 1280, 3)
    # The room remains visible around the dialogue, so sample the middle of each choice.
    sample = pixels[234:650, 380:900]
    masks = [np.all(sample == rgb, axis=2).sum(axis=1) >= 160 for rgb in (NORMAL, FOCUS, HOVER)]
    rows = np.flatnonzero(np.logical_or.reduce(masks))
    groups = [group for group in np.split(rows, np.flatnonzero(np.diff(rows) > 1) + 1) if group.size > 14]
    assert len(groups) == 3, [group.tolist() for group in groups]
    return [(int(group[0]) + 234, int(group[-1]) + 234, int(np.argmax([mask[group].sum() for mask in masks])))
            for group in groups]


def point_at(window, call, x, y):
    width, height = window.extent()
    local = wintypes.POINT(round(x * width / 1280), round(y * height / 720))
    screen = wintypes.POINT(local.x, local.y)
    window.user.ClientToScreen.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.POINT)]
    assert window.user.ClientToScreen(window.handle, ctypes.byref(screen))
    assert window.user.SetCursorPos(screen.x, screen.y)
    call("wait-frames", frames=5)
    return (local.y & 0xffff) << 16 | (local.x & 0xffff)


def wait_voice(call, folder, expected):
    deadline = time.monotonic() + 15
    while expected not in opened_voice(folder):
        assert time.monotonic() < deadline, ("Conversation voice did not start", expected)
        call("wait-frames", frames=5)
    call("wait-frames", frames=3)


def begin_conversation(click, profile):
    deadline = time.monotonic() + 35
    while not list(profile.glob("project-*/save-work-conversation.json")):
        assert time.monotonic() < deadline, "The break conversation did not open"
        click("room-voice-talk", wait=12)
        time.sleep(.12)
    assert checkpoint(profile, 1) == [1, 7, 1, 0]


def subtitle(path):
    with Image.open(path) as image:
        pixels = np.asarray(image.convert("RGB"))
    pane = pixels[400:665, 308:960]
    assert np.count_nonzero(np.all(pane == [23, 49, 43], axis=2)) > 2600
    # Blank backgrounds are darker than the letter ink.
    panel_rows = np.all(pane == [23, 49, 43], axis=2).sum(axis=1) > 120
    ink = (pane.min(axis=2) > 172).sum(axis=1) > 9
    rows = np.flatnonzero(panel_rows & ink)
    groups = [part for part in np.split(rows, np.flatnonzero(np.diff(rows) > 5) + 1) if len(part) >= 5]
    return {"inkRows": int(rows.size), "lineCount": len(groups)}


def verify(player, resources, room, baseline, output, structure_only=False):
    document = room / "assets/timer.rml"
    markup = document.read_text(encoding="utf-8")
    assert 'aria-labelledby="room-choice-question"' in markup, "Missing work conversation presentation"
    assert "nav-down: #room-choice-option-2;" in markup
    if structure_only:
        return

    source = json.loads(baseline.read_bytes())["observed"][0]
    assert source["group"] == "pomodoroend_07" and len(source["branches"]) == 3
    output.mkdir()
    fixture = output / "fixture"
    with room_copy(room, fixture) as staged:
        script = staged / "assets/pomodoro.lua"
        old = "workChoice = new_work_choice(nil, translate)"
        rng = "function(limit) return limit and math.min(limit, 7) or 0 end"
        script.write_text(replace_once(script.read_text(encoding="utf-8"), old,
                          f"workChoice = new_work_choice({rng}, translate)"), encoding="utf-8", newline="\n")

    project = fixture / "project.azureproject"
    routes = []
    for language, locale, choice in (("zh-Hans", 3, 2), ("en", 2, 3)):
        profile = output / (language + "-profile")
        save(profile, project, "room-language", [1, locale])
        save(profile, project, "pomodoro-settings", [1, 25, 20, 2])
        hooks = {}

        def ready(window, call):
            window.user.ShowWindow(window.handle, 4)
            hooks.update(window=window, call=call)

        folder = output / language
        expected = [str(UUID(hex=source["introAudioGuid"])) + ".ogg",
                    str(UUID(hex=source["branches"][choice-1]["audioGuid"])) + ".ogg"]
        with playing(player, project, resources, profile, folder, on_ready=ready) as (click, press, type_text, capture):
            window, call = hooks["window"], hooks["call"]
            click("timer-toggle-button")
            time.sleep(2)
            skip, = json.loads(project.read_bytes())["runtime"]["input"]["timer-skip"]
            press(skip, domain="game")
            begin_conversation(click, profile)
            wait_voice(call, folder, expected[0])
            intro = subtitle(capture("intro.png"))
            assert intro["lineCount"] == 1 and intro["inkRows"] > 8, intro
            assert checkpoint(profile, 2, timeout=35) == [1, 7, 2, 0]
            options = capture("options.png")
            initial = bands(options)
            position = wintypes.POINT()
            assert window.user.GetCursorPos(ctypes.byref(position))
            try:
                point_at(window, call, 1100, 510)
                key(window, call, 0x28)
                first = bands(capture("choice-key-first.png"))
                assert first[0][2] == 1 and first[1][2] == first[2][2] == 0, first
                key(window, call, 0x28)
                second = bands(capture("choice-key-second.png"))
                assert second[1][2] == 1 and second[0][2] == second[2][2] == 0, second
                key(window, call, 0x26)
                assert bands(capture("choice-key-up.png"))[0][2] == 1
                key(window, call, 0x28)
                if choice == 2:
                    key(window, call, 0x0d)
                else:
                    y0, y1, _ = initial[2]
                    at = point_at(window, call, 610, (y0 + y1) // 2)
                    assert bands(capture("choice-mouse-third.png"))[2][2] == 2
                    assert window.user.PostMessageW(window.handle, 0x0201, 1, at)
                    call("wait-frames", frames=4)
                    assert window.user.PostMessageW(window.handle, 0x0202, 0, at)
                    call("wait-frames", frames=4)
                assert checkpoint(profile, 3) == [1, 7, 3, choice]
            finally:
                window.user.SetCursorPos(position.x, position.y)
            wait_voice(call, folder, expected[1])
            response = subtitle(capture("response.png"))
            assert response["lineCount"] == (2 if locale == 2 else 1), response
            assert checkpoint(profile, 0, timeout=40) == [1, 0, 0, 0]
            key(window, call, 0x0d)
            assert checkpoint(profile, 0) == [1, 0, 0, 0]
            click("notes-toggle")
            click("note-text")
            type_text("Focus")
            click("note-save")
            capture("returned.png")
        assert saved_notes(profile)[2][0][2] == "Focus"
        voice = opened_voice(folder)
        assert all(voice.count(name) == 1 for name in expected), voice
        routes.append({"language": language, "input": "keyboard" if choice == 2 else "mouse",
                       "choice": choice, "optionBands": initial, "introText": intro,
                       "responseText": response, "audio": expected, "finalCheckpoint": [1, 0, 0, 0],
                       "noteFieldAcceptedInput": True})

    report = {"playerSHA256": digest(player), "documentSHA256": digest(document),
              "baselineSHA256": digest(baseline), "group": source["group"], "routes": routes}
    (output / "conversation-layout.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "baseline", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    parser.add_argument("--structure-only", action="store_true")
    verify(**vars(parser.parse_args()))
