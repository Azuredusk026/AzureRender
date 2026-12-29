"""Exercise the staged browser with public example assets and a three-song fixture."""

import argparse
import json
from pathlib import Path
import tempfile

from tools.npr_room.room_dashboard import ASSETS, music_controller
from tools.npr_room.room_music_browser import browser_controller, browser_document
from tools.npr_room.room_ui_replay import compile_replay, ROUTES
from tools.npr_room.room_utility_panels import window_sections
from tools.npr_room.test_pomodoro_runtime import run


def verify(library):
    groups = json.loads((ASSETS / "room-window-sections.json").read_bytes())
    rows = [f'<button id="room-select-window-reference-window-{i}" data-action="select-{i}">View</button>'
            for i in reversed(range(29))]
    windows = '<div id="room-window-options-list">' + "\n".join(rows) + "</div>"
    grouped = window_sections(windows, groups)
    assert grouped.count('class="window-section"') == 4 and grouped.count("<button") == 29
    assert grouped.index("views-nature") < grouped.index('data-action="select-4"') < grouped.index("views-weather")
    for invalid in (windows.replace(rows[0], ""), windows.replace(rows[0], rows[1])):
        try:
            window_sections(invalid, groups)
        except ValueError:
            continue
        raise AssertionError("Expected an incomplete or duplicate window menu to fail")
    manifest = json.loads(ROUTES.read_bytes())
    for timeline in manifest["routes"].values():
        inputs = {action: [] for _, action in timeline}
        inputs["reserved"] = [300]
        bindings, replay = compile_replay(inputs, timeline, manifest["fps"])
        assert len(replay["actions"]) == 2 + 2 * len(timeline)
        assert all(inputs[action] == [] and bindings[action][0] != 300 for _, action in timeline)
        assert all(down["down"] and not up["down"] and down["key"] == up["key"]
                   for down, up in zip(replay["actions"][2::2], replay["actions"][3::2]))
    markup = browser_document('<style></style><div id="music-list-box"></div>', 3)
    for index in range(1, 4):
        assert markup.count(f'data-action="music-browse-{index}"') == 1
    assert 'data-action="music-browse-4"' not in markup
    program = music_controller((ASSETS / "music.lua").read_text(encoding="utf-8"))
    with tempfile.TemporaryDirectory() as directory:
        controller = Path(directory) / "browser.lua"
        controller.write_text('''room_music_catalog = {
    {"one", "one.ogg", "First", "A", 180, false},
    {"two", "two.ogg", "Second", "B", 180, true, "ending"},
    {"three", "three.ogg", "Third", "C", 180, false},
}
room_music_autoplay = false
''' + browser_controller(program), encoding="utf-8")
        run(library, [controller, ASSETS.parent / "tests/music-browser.lua"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lua", type=Path, required=True)
    verify(parser.parse_args().lua)
