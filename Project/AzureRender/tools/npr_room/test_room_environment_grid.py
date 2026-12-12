"""Test icon coverage and preset persistence without mounting the reference project."""
import argparse
import json
from pathlib import Path
import tempfile

from tools.npr_room.room_dashboard import ASSETS
from tools.npr_room.room_environment_grid import menu
from tools.npr_room.test_pomodoro_runtime import run


def verify(library):
    data = json.loads((ASSETS / "environment-icons.json").read_bytes())
    sections = json.loads((ASSETS / "room-window-sections.json").read_bytes())
    views = sorted(i for group in sections.values() for i in group)
    sounds = sorted(int(i) for group in data["sounds"].values() for i in group)
    assert views == list(range(29)) and len(data["views"]) == len(views)
    assert sounds == sorted(set(range(30)) - {5, 6})
    assert data["presetCount"] == 5
    ids = [f"room-select-window-reference-window-{i}" for i in views]
    document = '<style>src: "private-source-atlas-0.png";</style>'
    document += "".join(f'<button id="{k}" data-action="{k}">view</button>' for k in ids)
    document += '<span id="ambient-title"></span><div id="ambient-rows">'
    document += "".join(f'<button data-action="ambient-select-{i}">sound</button>' for i in sounds)
    document += "</div>"
    result = menu(document, data, "")
    assert result.count('class="env-glyph"') == result.count('class="env-lock"') == 57
    assert result.count('data-action="ambient-preset-') == 5
    script = (ASSETS / "environment-presets.lua").read_text(encoding="utf8")
    test = (ASSETS.parent / "tests/environment-presets.lua").read_text(encoding="utf8")
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / "test.lua"
        path.write_text(script + "\n" + test, encoding="utf8")
        run(library, [path])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lua", type=Path, required=True)
    verify(parser.parse_args().lua)
