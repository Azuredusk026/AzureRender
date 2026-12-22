"""Generated fixtures for Room's optional data-backed controller."""

from copy import deepcopy
from hashlib import sha256
from unittest import TestCase
from unittest.mock import patch

from . import room_script_data as data
from .room_graphics_live import materialize
from .room_language import FIELDS


def client():
    return dict(nodes=[dict(id="room-timer", components={
        "azure.script": dict(type="azure.script", version=1, data=dict(asset="assets:/pomodoro.lua"))})])


def payload():
    return {name: [dict(counter=3, flags=[False, False, True])] for name in data.BLOCKS}


def fingerprint(doc):
    return sha256(data.encode(doc)).hexdigest()


class RoomTablesTests(TestCase):
    def test_separate_bindings_keep_asset_identity(self):
        source = client()
        original = deepcopy(source)
        level, entries = data.bind(source, "return 1", payload(), {"assets/code.lua"})
        self.assertEqual(source, original)
        self.assertEqual(level["nodes"][0]["components"]["azure.script"]["data"]["librarySet"],
                         "assets:/room-content.azlualibs")
        self.assertEqual(len(entries), 10)
        self.assertEqual(len({v["id"] for name, v in entries.items() if name.endswith(".azmeta")}), 5)
        self.assertEqual(data.bind(client(), "return 1", payload(), set())[1], entries)
        files = {name: fingerprint(doc) for name, doc in entries.items()}
        inventory = dict(scriptTables=True, storyWindows=True, overrides=["base", *files])
        original_inputs = dict(files, base="a")
        checked, rest = data.verify(inventory, original_inputs)
        self.assertEqual(checked["overrides"], ["base"])
        self.assertEqual(rest, {"base": "a"})
        self.assertEqual(len(original_inputs), 11)
        self.assertEqual(len(inventory["overrides"]), 11)
        for name in files:
            with self.subTest(name=name), self.assertRaises(ValueError):
                data.verify(inventory, {k: v for k, v in original_inputs.items() if k != name})
            if name.endswith((".azmeta", ".azlualibs")):
                with self.subTest(name=name), self.assertRaises(ValueError):
                    data.verify(inventory, {**original_inputs, name: "0" * 64})
        for change in ({"scriptTables": 1}, {"storyWindows": False},
                       {"overrides": [*inventory["overrides"], "base"]}):
            with self.assertRaises(ValueError):
                data.verify({**inventory, **change}, original_inputs)

    def test_reject_incomplete_or_oversized_inputs(self):
        for existing in ({data.LIBRARY}, {data.table_file("choices") + ".azmeta"}):
            with self.assertRaises(ValueError):
                data.bind(client(), "", payload(), existing)
        for source in ({"nodes": []}, {"nodes": client()["nodes"] * 2}):
            with self.assertRaises(ValueError):
                data.bind(source, "", payload(), set())
        level, _ = data.bind(client(), "", payload(), set())
        with self.assertRaises(ValueError):
            data.bind(level, "", payload(), set())
        for program, tables in (("x" * 2**20, payload()), ("", {}),
                                ("", dict(payload(), timer=["x" * 2**22])),
                                ("", dict(payload(), choices=[float("nan")]))):
            with self.assertRaises(ValueError):
                data.bind(client(), program, tables, set())
        with self.assertRaises(ValueError):
            materialize(None, None, None, None, "test", script_tables=True)

    def test_compiler_requires_exact_declaration(self):
        sample = "local room_story_chapters = {1}\n"
        after = "local opening_tracks = {}"
        with patch.object(data, "BLOCKS", {"chapters": ("local room_story_chapters = ", "local opening_tracks = ",
                                                       sha256(sample.encode()).hexdigest())}):
            self.assertEqual(data.controller(sample + after), "local room_story_chapters = datasets.chapters\n" + after)
            for code in (sample, sample + sample + after, after + sample, sample.replace("1", "2") + after):
                with self.assertRaises(ValueError):
                    data.controller(code)

    def test_numeric_motion_and_seven_languages(self):
        line = dict(translations={k: "caption " + k for k in FIELDS}, asset="voice/a.ogg",
                    frames=3, sampleRate=4, delay=.1, hold=.2, localization="a", bodyMotion=4,
                    animationCue=0, speakBeforeMotion=True)
        self.assertEqual(data.voice_line(line)[1], ["caption " + k for k in FIELDS])
        motion = dict(state="s", seconds=1.25, cues={"0": 0, "2": .25})
        table = dict(motions={"4": {}}, selectors={}, groups={"21": [line]})
        bundle = dict(motions={"4": motion}, sourceSHA256=data.TIMER_LOCK)
        self.assertEqual(data.timer_data(table, bundle)["groups"]["21"][0]["seconds"], .75)
        for key in ("-1", "01", "3.0", "１２", "__index"):
            with self.assertRaises(ValueError):
                data.timer_data(dict(table, groups={key: [line]}), bundle)
        with self.assertRaises(ValueError):
            data.timer_data(table, dict(bundle, sourceSHA256="0" * 64))
