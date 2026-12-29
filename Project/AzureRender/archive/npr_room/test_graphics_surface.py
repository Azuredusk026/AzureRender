"""Replay the original room settings entry and keep the native window controls live."""
import argparse
import json
from pathlib import Path
import time

import numpy as np
from PIL import Image
from test_notes_player import playing
from test_room_window_player import physical_client_pixels
from test_pomodoro_runtime import run as run_lua
from reference_inventory import digest


def compare_control(reference, actual, centre, radius, minimum):
    with Image.open(reference) as im:
        assert im.size == (856, 511)
        source = np.asarray(im.convert("L").crop((1, 30, 854, 510)), dtype=float)
    with Image.open(actual) as im:
        target = np.asarray(im.convert("L").resize((853, 480), Image.Resampling.LANCZOS), dtype=float)
    cx, cy = centre
    patch = source[cy-radius:cy+radius, cx-radius:cx+radius].ravel()
    matches = []
    for dx in range(-3, 4):
        for dy in range(-3, 4):
            x, y = cx + dx, cy + dy
            shifted = target[y-radius:y+radius, x-radius:x+radius].ravel()
            if shifted.std():
                matches.append((np.corrcoef(patch, shifted)[0,1], dx, dy))
    score, dx, dy = max(matches)
    assert score >= minimum, (reference, centre, score, dx, dy)
    return {"correlation": round(float(score), 4), "offsetPixels": [dx, dy], "referenceSHA256": digest(reference)}


def verify(player, resources, room, output, references, source_controls=False):
    output.mkdir()
    doc = room / "assets/timer.rml"
    assert 'id="settings-tab-graphics"' in doc.read_text(encoding="utf-8"), "Missing the normal graphics tab"
    if source_controls:
        fixture = Path(__file__).resolve().parents[2] / "examples/npr-room/tests/graphics-selection.lua"
        run_lua(player.with_name("lua.dll"), [room / "assets/display.lua", fixture])
    profile = output / "profile"
    control = {}
    def ready(window, call):
        control.update(call=call, window=window)

    with playing(player, room / "project.azureproject", resources, profile, output / "window", on_ready=ready) as (click, press, type_text, capture):
        before = capture("room.png")
        click("display-toggle")
        click("settings-tab-graphics")
        control["call"]("wait-frames", frames=24)
        if source_controls:
            def wait_extent(width, height):
                deadline = time.monotonic() + 15
                with physical_client_pixels():
                    while control["window"].extent() != [width, height]:
                        assert time.monotonic() < deadline, control["window"].extent()
                        time.sleep(.05)

            click("settings-mode-windowed")
            click("settings-vsync-off")
            click("display-resolution")
            capture("resolution-options.png")
            click("settings-resolution-1")
            wait_extent(1600, 900)
            with Image.open(capture("1600x900.png")) as larger:
                assert larger.size == (1600, 900)
            click("display-resolution")
            click("settings-resolution-0")
            wait_extent(1280, 720)
            display, = profile.glob("project-*/save-room-window-settings.json")
            assert json.loads(display.read_bytes())["payload"][1:3] == [0, 0]
            click("settings-vsync-on")
            vsync, = profile.glob("project-*/save-room-vsync.json")
            assert json.loads(vsync.read_bytes())["payload"] == [1, True]
            click("settings-vsync-on")
            assert json.loads(vsync.read_bytes())["payload"] == [1, True]
            click("settings-vsync-off")
            assert json.loads(vsync.read_bytes())["payload"] == [1, False]
        first = capture("graphics.png")
        click("display-frame-inactive")
        press(269)
        for _ in range(6):
            press(259)
        type_text("25")
        click("display-frame-active")
        deadline = time.monotonic() + 8
        while not list(profile.glob("project-*/save-room-frame-rates.json")):
            assert time.monotonic() < deadline
            time.sleep(.05)
        path, = profile.glob("project-*/save-room-frame-rates.json")
        assert json.loads(path.read_bytes())["payload"][2] == 25
        click("settings-close")
        closed = capture("closed.png")
        with Image.open(before) as a, Image.open(first) as b, Image.open(closed) as c:
            assert a.size == b.size == c.size == (1280, 720)
            # The unlabelled left margin remains clear of fields, text and controls.
            margin = (260, 150, 330, 285)
            baseline, shown, restored = (float(np.median(np.asarray(im.convert("L").crop(margin))))
                                         for im in (a, b, c))
            assert shown + 10 < min(baseline, restored), (baseline, shown, restored)
    retail = references / "original-graphics-settings.png"
    gear = (round(1854 * 853 / 1920), round(922 * 480 / 1080))
    comparison = {"normal": compare_control(references / "original-day-room-1280.png", before, gear, 9, .70),
                  "active": compare_control(retail, first, gear, 9, .70)}
    report = {"gear": comparison, "documentSHA256": digest(doc), "playerSHA256": digest(player), "inactiveFPS": 25,
              "open": digest(first), "closed": digest(closed)}
    if source_controls:
        report["panelControls"] = {
            name: compare_control(retail, first, centre, radius, minimum)
            for name, centre, radius, minimum in (
                ("close", (684, 10), 5, .70), ("graphicsTab", (294, 43), 9, .70),
                ("settingsTitle", (192, 16), 8, .65), ("windowed", (558, 100), 6, .70))
        }
        report["clientPixels"] = [[1280, 720], [1600, 900], [1280, 720]]
        report["largerFrameSHA256"] = digest(output / "window/1600x900.png")
        report["windowPreference"] = json.loads(display.read_bytes())["payload"]
        report["finalVsync"] = json.loads(vsync.read_bytes())["payload"]
    (output / "graphics-interface.json").write_text(json.dumps(report, indent=2), encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("player", "resources", "room", "output", "references"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument("--source-controls", action="store_true")
    args = parser.parse_args()
    verify(**vars(args))
