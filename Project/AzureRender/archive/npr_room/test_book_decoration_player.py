"""Replay the five book arrangements through the normal room menu."""
import argparse
import itertools
import json
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from test_notes_player import playing
from test_purchase_room_player import expect_hidden
from test_story_player import book_pixels, slot
from test_unlock_room_player import save


def replay(player, resources, room, output):
    output.mkdir()
    project = room / "project.azureproject"
    locked, unlocked = output / "new-profile", output / "chapter-profile"
    history = ["tutorial_01", *(f"main_{i:02}" for i in range(1, 34)), "later_01"]
    save(unlocked, project, "room-unlocks", [1, history, [], []])
    windows = []

    def ready(window, _call):
        windows.append(dict(pid=window.pid, title=window.title()))

    def run(profile, name):
        return playing(player, project, resources, profile, output / name, on_ready=ready)

    with run(locked, "locked") as (click, _, _, capture):
        click("books-open")
        for index in range(1, 6):
            expect_hidden(click, f"book-layout-{index}")
        locked_menu = capture("locked.png")
        click("books-open")
        default = capture("default.png")
    from PIL import Image, ImageChops
    with Image.open(locked_menu) as shown, Image.open(default) as closed:
        box = (200, 63, 500, 105)
        assert ImageChops.difference(shown.convert("RGB").crop(box), closed.convert("RGB").crop(box)).getbbox(), (
            "Opening the locked book menu must show its localized message")
    assert slot(locked, "room-book-layout") is None

    images = {}
    with run(unlocked, "choices") as (click, _, _, capture):
        for index in (2, 3, 5, 1, 4):
            click("books-open")
            if index == 2:
                capture("choices.png")
            click(f"book-layout-{index}")
            assert slot(unlocked, "room-book-layout") == [1, f"Book_{index}"]
            click("books-open")
            images[index] = capture(f"book-{index}.png")

    with run(unlocked, "restart") as (click, _, _, capture):
        restored = capture("restored.png")
        assert slot(unlocked, "room-book-layout") == [1, "Book_4"]
        click("books-open")
        click("book-layout-1")
        assert slot(unlocked, "room-book-layout") == [1, "Book_1"]

    save(unlocked, project, "room-book-layout", [2, "Book_5"])
    file, = unlocked.glob("project-*/save-room-book-layout.json")
    original = file.read_bytes()
    with run(unlocked, "future") as (click, _, _, capture):
        click("books-open")
        expect_hidden(click, "book-layout-1")
        capture("future.png")
    assert file.read_bytes() == original
    differences = {f"{i}-{j}": book_pixels(images[i], images[j]) for i, j in itertools.combinations(sorted(images), 2)}
    result = dict(windows=windows, layouts=list(sorted(images)), locked=True, protectedFuture=True,
                  coldRestorePixels=book_pixels(images[4], restored), defaultPixels=book_pixels(images[1], default),
                  distinctPixels=differences)
    (output / "result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    assert all(differences.values()) and result["coldRestorePixels"] == result["defaultPixels"] == 0, result
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for arg in ("player", "resources", "room", "output"):
        parser.add_argument("--" + arg, type=Path, required=True)
    print(json.dumps(replay(**{name: path.resolve() for name, path in vars(parser.parse_args()).items()})))
