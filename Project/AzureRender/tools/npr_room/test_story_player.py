"""Replay the opening chapter controls, original captions, and completion in native Players."""

import argparse
import ctypes
from ctypes import wintypes
from contextlib import contextmanager
import json
import os
from pathlib import Path
import sys
from tempfile import TemporaryDirectory
import time
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))

from reference_inventory import digest
from test_notes_player import playing
from test_room_voice_player import opened_voice
from tools.npr_room.room_language import FIELDS
from tools.npr_room.story_chapters import lua_value, translations


EXAMPLE = Path(__file__).resolve().parents[2] / "examples/npr-room"
PREFIX = "opening-story-"


@contextmanager
def route_fixture(room, chapters, inventory):
    receipt = json.loads((room / "opening-dialogue-receipt.json").read_bytes())
    story = json.loads(chapters.read_bytes())
    playlist = json.loads((room / "music-receipt.json").read_bytes())["tracks"]
    music_titles = {command["arguments"][0] for chapter in story["chapters"] for command in chapter["commands"]
                    if command["command"] in ("PlayBGM", "TalkLogOnlyPlayBGM")}
    music = {}
    for title in music_titles:
        asset, = (track for track in playlist if track["title"] == title)
        assert digest(room / "assets" / asset["asset"]) == asset["sha256"]
        music[title] = asset["asset"]
    assert receipt["sourceSHA256"] == digest(chapters)
    assert story["sourceSHA256"]["inventory"] == digest(inventory)
    project = json.loads((room / "project.azureproject").read_bytes())
    scene = json.loads((room / "assets/room.azurelevel").read_bytes())
    name = "capture-story-route"
    level = f"assets:/{name}.azurelevel"
    project["startupScene"] = level
    control_names = ["start", "log", "next", "auto", "heroine",
                     *(f"option-{index}" for index in range(1, 5)),
                     *(f"replay-{index}" for index in range(1, 3))]
    project["runtime"]["input"].update({PREFIX + label: [] for label in control_names})
    for identifier, type_name, data in (
        ("opening-story-voice", "azure.audio-source", {"volume": .5}),
        ("opening-story-music", "azure.audio-source", {"volume": 0, "loop": True}),
        ("opening-story-noise", "azure.screen-noise", {}),
        ("opening-story-route", "azure.script", {"asset": f"assets:/{name}.lua"}),
    ):
        scene["nodes"].append({"id": identifier, "components": {type_name: {"type": type_name, "version": 1, "data": data}}})
    for node in scene["nodes"]:
        ui = node["components"].get("azure.game-ui")
        if ui and ui["data"]["asset"] == "assets:/timer.rml":
            ui["data"]["asset"] = f"assets:/{name}.rml"
    localized = {row["ID"]: row for row in json.loads(inventory.read_bytes())["localization"]}
    config = {
        "room_story_chapters": story["chapters"], "opening_tags": list(FIELDS),
        "opening_language_default": receipt["languageDefault"],
        "opening_music": {title: f"assets:/{asset}" for title, asset in music.items()},
        "opening_labels": {key: translations(localized[label]) for key, label in
                           (("log", "ui_story_title"), ("auto-label", "ui_scenario_auto"))},
    }
    source = "\n".join(f"local {key} = {lua_value(value)}" for key, value in config.items()).encode("utf-8")
    code = b"\n".join((source, (room / "assets/opening-dialogue-program.lua").read_bytes(),
                       *((EXAMPLE / "assets" / item).read_bytes() for item in
                         ("story-progress.lua", "story-reader.lua", "story-player.lua", "story-music.lua", "story-noise.lua")),
                       (EXAMPLE / "tests/story-player-native.lua").read_bytes()))
    template = (EXAMPLE / "assets/story-player.rml").read_text(encoding="utf-8")
    style, controls = template.split("</style>", 1)
    style += "#opening-tutorial-clock { position: absolute; right: 14dp; top: 14dp; width: 270dp; height: 90dp; border: 2dp solid #f0c58e; pointer-events: none; }"
    controls += '<div id="opening-tutorial-clock" style="display: none;"></div>'
    markup = (room / "assets/timer.rml").read_text(encoding="utf-8")
    assert markup.count("</style>") == 1 and markup.count("</body>") == 1
    markup = markup.replace("</style>", style + "</style>").replace("</body>", controls + "</body>")
    artifacts = {
        room / f"{name}.azureproject": json.dumps(project).encode("utf-8"),
        room / "assets" / f"{name}.azurelevel": json.dumps(scene).encode("utf-8"),
        room / "assets" / f"{name}.lua": code,
        room / "assets" / f"{name}.rml": markup.encode("utf-8"),
    }
    created = []
    try:
        for path, data in artifacts.items():
            with path.open("xb") as opened:
                created.append(path)
                opened.write(data)
        yield next(iter(artifacts)), level, story["chapters"], {"playlist": playlist[0]["asset"], **music}
    finally:
        for path in reversed(created):
            path.unlink()


def read_save_bytes(path):
    if sys.platform != "win32":
        return path.read_bytes()
    import msvcrt

    # Let ReplaceFileW publish a new snapshot while this handle reads the old one.
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    create_file = kernel.CreateFileW
    create_file.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p,
                            wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    create_file.restype = wintypes.HANDLE
    generic_read = 0x80000000
    share_read_write_delete = 1 | 2 | 4
    open_existing = 3
    handle = create_file(str(path), generic_read, share_read_write_delete, None, open_existing, 0, None)
    if handle == ctypes.c_void_p(-1).value:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        fd = msvcrt.open_osfhandle(handle, os.O_RDONLY | os.O_BINARY)
    except OSError:
        kernel.CloseHandle.argtypes = [wintypes.HANDLE]
        kernel.CloseHandle(handle)
        raise
    with os.fdopen(fd, "rb") as stream:
        return stream.read()


def slot(profile, name):
    files = list(profile.glob(f"project-*/save-{name}.json"))
    if not files:
        return None
    path, = files
    try:
        data = json.loads(read_save_bytes(path))
    except OSError as error:
        if isinstance(error, FileNotFoundError) or getattr(error, "winerror", None) in (5, 32, 33):
            return None
        raise
    assert data["schemaVersion"] == 1
    return data["payload"]


@unittest.skipUnless(sys.platform == "win32", "Windows save snapshot replacement")
class SaveSnapshotReadTests(unittest.TestCase):
    def test_read_handle_allows_player_to_replace_save(self):
        import msvcrt

        kernel = ctypes.WinDLL("kernel32", use_last_error=True)
        replace = kernel.ReplaceFileW
        replace.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.LPCWSTR,
                            wintypes.DWORD, ctypes.c_void_p, ctypes.c_void_p]
        replace.restype = wintypes.BOOL
        open_handle = msvcrt.open_osfhandle

        with TemporaryDirectory() as folder:
            current = Path(folder) / "current.json"
            candidate = Path(folder) / "candidate.json"
            current.write_bytes(b'{"payload":"previous"}')
            candidate.write_bytes(b'{"payload":"next"}')

            def publish_while_reader_is_open(handle, flags):
                if not replace(str(current), str(candidate), None, 0, None, None):
                    raise ctypes.WinError(ctypes.get_last_error())
                return open_handle(handle, flags)

            with patch("msvcrt.open_osfhandle", side_effect=publish_while_reader_is_open):
                self.assertEqual(read_save_bytes(current), b'{"payload":"previous"}')
            self.assertEqual(current.read_bytes(), b'{"payload":"next"}')


def wait_for_slot(profile, name, predicate, wait, on_wait=None):
    deadline = time.monotonic() + wait
    while time.monotonic() < deadline:
        if on_wait is not None:
            on_wait()
        value = slot(profile, name)
        if value is not None and predicate(value):
            return value
        time.sleep(.25)
    raise AssertionError(f"{name} was {slot(profile, name)}")


def wait_for_choice(screenshot, room, number, seconds, evidence, *, extent=(1280, 720)):
    """Wait for the button face, since hidden Rml elements can retain their last bounds."""
    import numpy as np
    from PIL import Image

    with Image.open(room / "assets/story-choice.png") as source:
        normal = np.asarray(source.convert("RGB"))[37, 160].astype(float)
    end = time.monotonic() + seconds
    while True:
        path = screenshot(evidence + ".png")
        with Image.open(path) as frame:
            assert frame.size == extent, frame.size
            # PC Canvas at 1920 logical pixels, 978 x 74 button, 14 pixel spacing.
            x = round((471 + 160) * extent[0] / 1920)
            y = round((540 + 45 + 37 + (number - 1) * 88) * extent[1] / 1080)
            region = np.asarray(frame.convert("RGB"))[y-2:y+3, x-2:x+3]
            if np.max(np.abs(np.median(region, axis=(0, 1)) - normal)) < 18:
                return
        if time.monotonic() >= end:
            raise AssertionError(f"Choice {number} face did not appear: {path}")
        path.unlink()
        time.sleep(.35)


def assert_locked(click):
    try:
        click(PREFIX + "start")
    except AssertionError as rejected:
        reply, = rejected.args
        assert reply["code"] == "InvalidRequest"
        assert reply["message"] in ("Game UI target is outside the viewport", "Game UI target has no pointer interaction")
    else:
        raise AssertionError("Level one unexpectedly exposed the first chapter")


def compare_voices(folder, chapters, expected_rows):
    source = {Path(row["asset"]).name: row["row"] for chapter in chapters for row in chapter["commands"] if row.get("asset")}
    actual = [source[file] for file in opened_voice(folder) if file in source]
    assert actual == expected_rows, actual


def opened_music(folder):
    lines = (folder / "stderr.log").read_text(encoding="utf-8").splitlines()
    return [Path(line.rsplit(" source: ", 1)[1]).name
            for line in lines if " source: " in line and "assets\\music\\" in line]


@contextmanager
def normal_room_fixture(room, chapters, inventory):
    receipt = json.loads((room / "opening-story-room-receipt.json").read_bytes())
    project = room / "project.azureproject"
    assert receipt["chaptersSHA256"] == digest(chapters) and receipt["inventorySHA256"] == digest(inventory)
    assert receipt["startupScene"] == json.loads(project.read_bytes())["startupScene"] == "assets:/boot.azurelevel"
    assert receipt["roomScene"] == "assets:/room.azurelevel"
    for asset, field in (("room.azurelevel", "levelSHA256"), ("pomodoro.lua", "scriptSHA256"),
                         ("timer.rml", "documentSHA256")):
        assert digest(room / "assets" / asset) == receipt[field]
    playlist = json.loads((room / "music-receipt.json").read_bytes())["tracks"]
    yield project, receipt["roomScene"], json.loads(chapters.read_bytes())["chapters"], {
        "playlist": playlist[0]["asset"], **receipt["tracks"]}


def verify_editor_dialogue(editor, room, output):
    from editor_test_host import EditorHost
    from run_playable_long_run import NativeWindow

    folder = output / "editor"
    with EditorHost(editor, room / "project.azureproject", folder) as host:
        window = NativeWindow(host.process.pid)
        assert window.find() and window.title() == "AzureRender"
        assert host.workspace()["previewMode"] == "edit"
        host.edit("preview.play")
        deadline = time.monotonic() + 120
        while True:
            state = json.loads(host.query("game.state"))
            assert not state["scriptErrors"] and not state["presentationErrors"], state
            if state["levelReference"] == "assets:/room.azurelevel" and not state["loading"]:
                break
            assert time.monotonic() < deadline, state
            time.sleep(.2)
        host.call("input", domain="game-ui", event={"action": "click", "target": PREFIX + "start"})
        deadline = time.monotonic() + 55
        while not opened_voice(folder):
            assert time.monotonic() < deadline, "Editor did not start the tutorial voice"
            host.frames(4)
        assert host.workspace()["previewMode"] == "play"
        host.edit("preview.stop")
        assert host.workspace()["previewMode"] == "edit"
    return {"editorSHA256": digest(editor), "voices": opened_voice(folder), "stopMode": "edit"}


def book_pixels(before, after):
    import numpy as np
    from PIL import Image

    def region(path):
        with Image.open(path) as image:
            assert image.size == (1280, 720)
            return np.asarray(image.convert("RGB"))[484:539, 347:466]

    return int(np.count_nonzero(np.any(region(before) != region(after), axis=2)))


class MotionTrace:
    def __init__(self, room, chapters):
        self.path = room / "opening-story-motion-receipt.json"
        self.receipt = json.loads(self.path.read_bytes())
        assert self.receipt["chaptersSHA256"] == digest(chapters)
        assert self.receipt["graphSHA256"] == digest(room / "assets/heroine/humanoid-motion.json")
        self.parts = {"heroine-" + part for part in self.receipt["parts"]}
        assert len(self.parts) == 7
        self.routes = {}

    def observe(self, phase):
        samples = self.routes[phase] = []

        def record(state):
            parts = {pose["node"]: (pose["clip"], pose["time"], pose["previousClip"], pose["blend"])
                     for pose in state["animations"] if pose["node"] in self.parts}
            assert parts.keys() == self.parts and len(set(parts.values())) == 1, parts
            current, = set(parts.values())
            if not samples or state["frame"] != samples[-1][0]:
                samples.append((state["frame"], *current))

        def started(_, call):
            self.sample = lambda: record(json.loads(call("query", name="game.state")))

        return {"on_ready": started, "on_state": record}

    def proof(self):
        result = {}
        expected = {"tutorial": (401, 12, 15, 3), "chapter": (5, 1, 3, 1000, 1003)}
        for phase, commands in expected.items():
            frames = self.routes[phase]
            clips = [self.receipt["clipEntries"][str(command)] for command in commands]
            index = 0
            for _, clip, _, _, _ in frames:
                if clip == clips[index]:
                    index += 1
                    if index == len(clips):
                        break
            seen = sorted({clip for _, clip, _, _, _ in frames})
            assert index == len(clips), (phase, commands[index], seen)
            result[phase] = {"samples": len(frames), "orderedSourceMotions": list(commands), "observedClips": seen,
                             "blends": sorted({(previous, clip) for _, clip, _, previous, blend in frames
                                               if blend < 1 and previous != clip})}
            assert result[phase]["blends"], (phase, seen)
        return {"motionReceiptSHA256": digest(self.path), "synchronizedParts": len(self.parts), "routes": result}


def replay(player, room, resources, chapters, inventory, output, normal=False, books=False, body=False, dialogue=False):
    if (books or body or dialogue) and not normal:
        raise ValueError("Production UI and presentation checks require the normal room")
    output.mkdir()
    profile = output / "profile"
    tutorial = output / "tutorial"
    chapter = output / "chapter"
    fixture = normal_room_fixture if normal else route_fixture
    motion = MotionTrace(room, chapters) if body else None
    with fixture(room, chapters, inventory) as (project, level, authored, music):
        files = {label: Path(path).name for label, path in music.items()}
        book_slot = "room-book-layout"
        if books:
            from test_unlock_room_player import save

            receipt = json.loads((room / "story-book-layout-receipt.json").read_bytes())
            assert receipt["default"] == "Book_1" and len(receipt["geometry"]) == 11
            save(profile, project, book_slot, [1, "Book_5"])
            book_file, = profile.glob("project-*/save-room-book-layout.json")
            original = book_file.read_bytes()
        tutorial_hooks = motion.observe("tutorial") if motion else {}
        with playing(player, project, resources, profile, tutorial, level_reference=level,
                     **tutorial_hooks) as (click, press, _, screenshot):
            if books:
                tutorial_before = screenshot("books-before-tutorial.png")
            if dialogue:
                screenshot("room-before-dialogue.png")
            click(PREFIX + "start")
            if dialogue:
                click(PREFIX + "auto", wait=12)
                click(PREFIX + "next", wait=45)
                time.sleep(.5)
                screenshot("tutorial-manual.png")
                click(PREFIX + "next")
                click(PREFIX + "auto", wait=8)
            original_faces = (room / "assets/story-choice.png").is_file()
            if original_faces:
                wait_for_choice(screenshot, room, 1, 70, "first-choice")
            click(PREFIX + "option-1", wait=70)
            if books:
                tutorial_during = screenshot("books-during-tutorial.png")
                assert book_file.read_bytes() == original
            if normal:
                press(77, domain="game")
                assert slot(profile, "timer-mode") is None
            click(PREFIX + "heroine", wait=38)
            for sequence, option in enumerate((1, 2, 3, 4, 1)):
                if original_faces:
                    wait_for_choice(screenshot, room, option, 85, f"choice-{sequence + 1}")
                click(PREFIX + f"option-{option}", wait=85)
            if normal:
                wait_for_slot(profile, "room-unlocks", lambda value: "tutorial_01" in value[1], 40,
                              motion.sample if motion else None)
                click("notes-toggle", wait=8)
                click("notes-toggle")
            else:
                tutorial_proof = wait_for_slot(profile, "opening-replay-proof", lambda value: value[0] == "tutorial_01", 40)
            assert slot(profile, "room-unlocks")[1] == ["tutorial_01"]
            assert_locked(click)
            tutorial_after = screenshot()
            if books:
                assert book_file.read_bytes() == original
        tutorial_rows = [9, 24, 30, 39, 44, 45, 46, 48, 57, 59, 62, 64, 67, 69, 72, 73, 74, 75, 76, 80, 85, 86]
        compare_voices(tutorial, authored, tutorial_rows)
        assert opened_music(tutorial) == [files["playlist"]]
        if not normal:
            assert {58, 63, 68} <= {row for row, _ in tutorial_proof[2]} and not tutorial_proof[1]
            assert [12, .7] in tutorial_proof[2] and [14, .7] in tutorial_proof[2] and [0, 0] not in tutorial_proof[2]
            assert tutorial_proof[3][0] > 0 and abs(tutorial_proof[3][1] - .05) < 1e-6

        chapter_hooks = motion.observe("chapter") if motion else {}
        with playing(player, project, resources, profile, chapter, level_reference=level,
                     **chapter_hooks) as (click, _, _, screenshot):
            assert_locked(click)
            click("timer-mode-button")
            click("timer-toggle-button")
            time.sleep(1.25)
            click("timer-end-button")
            progress = wait_for_slot(profile, "work-calendar", lambda value: value[0] == 2 and value[2][0] == 2, 12)
            click(PREFIX + "start", wait=10)
            if dialogue:
                click(PREFIX + "auto", wait=12)
                click(PREFIX + "next", wait=48)
                first_lines = [row for chapter_data in authored for row in chapter_data["commands"]
                               if row["row"] in (96, 97)]
                first_voice, next_voice = [Path(row["asset"]).name for row in first_lines]
                assert first_voice in opened_voice(chapter)
                time.sleep(first_lines[0]["frames"] / first_lines[0]["sampleRate"] + .5)
                assert next_voice not in opened_voice(chapter), "Chapter advanced with auto disabled"
                screenshot("chapter-manual.png")
                click(PREFIX + "next")
                deadline = time.monotonic() + 8
                while next_voice not in opened_voice(chapter):
                    assert time.monotonic() < deadline, "Manual click did not reach the next voiced line"
                    time.sleep(.1)
                click(PREFIX + "auto")
            if books:
                assert slot(profile, book_slot) == [1, "Book_1"]
            if normal:
                wait_for_slot(profile, "room-unlocks", lambda value: "main_01" in value[1], 110,
                              motion.sample if motion else None)
            else:
                chapter_proof = wait_for_slot(profile, "opening-replay-proof", lambda value: value[0] == "main_01", 110)
            assert slot(profile, "room-unlocks")[1] == ["tutorial_01", "main_01"]
            chapter_rows = [96, 97, 98, 99, 100, 101, 105, 106, 107, 108]
            compare_voices(chapter, authored, chapter_rows)
            assert opened_music(chapter) == [files["playlist"], files["NEWings"]]
            if books:
                chapter_after = screenshot("books-after-chapter.png")
            click(PREFIX + "log", wait=8)
            screenshot()
            click(PREFIX + "replay-1", wait=8)
            deadline = time.monotonic() + 8
            while files["Nostalgia"] not in opened_music(chapter) and time.monotonic() < deadline:
                time.sleep(.25)
            assert slot(profile, "room-unlocks")[1] == ["tutorial_01", "main_01"]
        assert opened_music(chapter) == [files["playlist"], files["NEWings"], files["Nostalgia"]]
        if books:
            fresh = output / "fresh-profile"
            with playing(player, project, resources, fresh, output / "fresh", level_reference=level) as (_, _, _, screenshot):
                default_books = screenshot("default-books.png")
                assert slot(fresh, book_slot) is None
            deltas = {
                "tutorialApply": book_pixels(tutorial_before, tutorial_during),
                "tutorialRestore": book_pixels(tutorial_before, tutorial_after),
                "chapterApply": book_pixels(tutorial_before, chapter_after),
                "chapterMatchesDefault": book_pixels(chapter_after, default_books),
            }
            assert deltas["tutorialApply"] > 100 and deltas["chapterApply"] > 100, deltas
            assert deltas["tutorialRestore"] == deltas["chapterMatchesDefault"] == 0, deltas
        if not normal:
            assert [index for index, _ in chapter_proof[2]] == [90, 91, 92, 93, 95, 102, 104, 109] and not chapter_proof[1]
            assert chapter_proof[3][0] > 0 and .029999 < chapter_proof[3][1] <= .050001
    report = {"launches": 2, "levelFromCountup": progress[2][0], "tutorialVoiceRows": tutorial_rows,
              "chapterVoiceRows": chapter_rows,
              "tutorialMusic": opened_music(tutorial), "chapterAndReplayMusic": opened_music(chapter),
              "playerSHA256": digest(player), "chaptersSHA256": digest(chapters)}
    if normal:
        for launch in (tutorial, chapter):
            warnings = (launch / "stderr.log").read_text(encoding="utf-8").splitlines()
            assert not [line for line in warnings if "[game-ui]" in line and "Syntax error parsing" in line], launch
        report.update(startupScene="assets:/boot.azurelevel", roomScene=level,
                      roomReceiptSHA256=digest(room / "opening-story-room-receipt.json"))
        if dialogue:
            report["dialogue"] = {"width": 1280, "height": 720, "language": "ZhHans",
                                  "manualChapterRows": [96, 97], "images": ["tutorial/room-before-dialogue.png",
                                  "tutorial/tutorial-manual.png", "chapter/chapter-manual.png", "tutorial/notes.png"]}
        if books:
            report.update(launches=3, bookPixels=deltas, bookRegion=[347, 484, 466, 539],
                          layoutReceiptSHA256=digest(room / "story-book-layout-receipt.json"),
                          bookSaveAfterLatestMain=slot(profile, book_slot), tutorialSavePreserved=True)
        if motion:
            report["bodyMotion"] = motion.proof()
    else:
        report.update(tutorialEffects=tutorial_proof[2], chapterEffects=chapter_proof[2],
                      nonzeroNoiseFramesAndPeak={"tutorial": tutorial_proof[3], "chapter": chapter_proof[3]})
    (output / "opening-route-replay.json").write_text(json.dumps(report) + "\n", encoding="utf-8")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for option in ("player", "room", "resource-root", "chapters", "inventory", "output"):
        parser.add_argument("--" + option, type=Path, required=True)
    parser.add_argument("--normal-room", action="store_true")
    parser.add_argument("--verify-books", action="store_true")
    parser.add_argument("--verify-dialogue", action="store_true")
    parser.add_argument("--verify-body", action="store_true")
    parser.add_argument("--editor", type=Path)
    args = parser.parse_args()
    result = replay(args.player.resolve(), args.room.resolve(), args.resource_root.resolve(),
                            args.chapters.resolve(), args.inventory.resolve(), args.output.resolve(),
                            args.normal_room, args.verify_books, args.verify_body, args.verify_dialogue)
    if args.editor:
        result["preview"] = verify_editor_dialogue(args.editor, args.room, args.output)
        (args.output / "opening-route-replay.json").write_text(json.dumps(result) + "\n", encoding="utf-8")
    print(json.dumps(result))
