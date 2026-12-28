"""The menu and voice selectors must be compiled from the original catalog."""
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))


class PerformanceIndex(unittest.TestCase):
    def setUp(self):
        self.config = {"shelves": {"stories": {"title": "archive", "include": ["Main", "Side*"]}},
                       "signals": {"start": ["Welcome"]}, "messages": {"auto": "auto"}}
        self.data = {"text": {"archive": {"en": "Chapter"}, "auto": {"en": "Auto"}, "a": {"en": "A"},
                              "b": {"en": "B"}}, "voices": {"a": "assets:/voice.wav"},
                     "chapters": [
                         {"id": "one", "type": "Main", "rows": [{"op": "Selection", "text": "a"},
                            {"op": "Selection", "text": "b"}, {"op": "Text", "text": "a", "args": ["0","0","1"]}]},
                         {"id": "two", "type": "SideA", "rows": [{"op": "Text", "text": "a"}]},
                         {"id": "three", "type": "Welcome", "rows": [{"op": "VoiceText", "text": "a"}]},
                         {"id": "empty", "type": "SideA", "rows": [{"op": "Text"}]}]}

    def test_only_readable_chapters_and_authored_choice_count(self):
        from unity_novel import performance
        result = performance(self.data, self.config)
        self.assertEqual(result["shelves"]["stories"]["chapters"], [1, 2])
        self.assertEqual(result["signals"]["start"], [3])
        self.assertEqual(result["choices"], 2)
        self.assertEqual(result["excluded"], ["empty"])

    def test_scenery_unlock_index_follows_master_order_and_real_purchases(self):
        from unity_novel import performance
        self.config["signals"]["scenery"] = ["Side*"]
        self.data["environments"] = [{"key": "river", "access": {"kind": "purchase"}, "window": 9}]
        book = self.data["chapters"][1]
        book.update(content="PurchaseEnvironment", args=["river"])
        self.data["chapters"].append(dict(book, id="later"))
        self.assertEqual(performance(self.data, self.config)["windowStories"], {"river": [2, 5]})
        for change in ({"key": "other"}, {"access": {"kind": "free"}}, {"window": None}):
            with self.subTest(change=change), self.assertRaisesRegex(ValueError, "window"):
                self.data["environments"] = [dict(key="river", access={"kind": "purchase"}, window=9) | change]
                performance(self.data, self.config)

    def test_source_aliases_fail_before_a_button_is_registered(self):
        from unity_novel import performance
        self.config["signals"]["start"] = ["NotPresent"]
        with self.assertRaisesRegex(ValueError, "signal"):
            performance(self.data, self.config)
        self.config["signals"] = {}
        self.config["shelves"]["stories"]["title"] = "missing"
        with self.assertRaisesRegex(ValueError, "title"):
            performance(self.data, self.config)

    def test_series_menu_requires_bound_labels(self):
        from unity_novel import performance
        self.data["episodes"] = {"series": [{"chapters": [1, 2]}]}
        self.config["shelves"]["series"] = {"title": "archive", "selectSeries": True}
        self.assertEqual(performance(self.data, self.config)["shelves"]["series"]["chapters"], [1])
        self.config["messages"]["normal"] = "ui_unresolved"
        with self.assertRaisesRegex(ValueError, "localized"):
            performance(self.data, self.config)

    def test_only_used_one_shot_audio_is_copied_into_the_runtime_table(self):
        from unity_novel import sound_cues
        data = {"a": {"name": "Chime", "asset": "assets:/a.ogg"},
                "b": {"name": "Noise", "asset": "assets:/b.wav"}}
        chapters = [{"rows": [{"op": "PlaySE", "args": ["Noise"]}, {"op": "PlayBGM", "args": ["Chime"]}]}]
        self.assertEqual(sound_cues(chapters, data), {"Noise": "assets:/b.wav"})
        data["b2"] = {"name": "Noise", "asset": "assets:/b2.wav"}
        with self.assertRaisesRegex(ValueError, "sound"):
            sound_cues(chapters, data)


class StoryMenus(unittest.TestCase):
    def test_each_shelf_has_stable_navigation_and_the_stage_starts_closed(self):
        from types import SimpleNamespace as Obj
        from unity_novel import dialogue, novel_menu, performance
        from unity_widgets import MenuWriter
        case = PerformanceIndex()
        case.setUp()
        opts = case.config
        opts["messages"].update(back="return", replay="again", next=">", again="reset")
        view = {"novel": performance(case.data, opts)}
        canvas = Obj(controls=[], css=[], text=Obj(bind=lambda k, v: v))
        ids = set()
        item = {"id": "unity-history", "items": []}
        shelf = novel_menu(MenuWriter(canvas, ids, item), view, "History", "stories")
        self.assertIn("unity-history-episode-7", shelf)
        self.assertIn("unity-history-shelf-1", shelf)
        stage = dialogue(canvas, ids, view)
        self.assertIn('id="unity-dialogue"', stage)
        self.assertIn('id="unity-dialogue-choice-2"', stage)
        self.assertNotIn('id="unity-dialogue-choice-3"', stage)
        self.assertNotIn("ui_", stage)
        self.assertIn('style="display:none"', stage)
        self.assertFalse(any(q["initiallyVisible"] for q in canvas.controls))
        self.assertEqual(len({q["id"] for q in canvas.controls}), len(canvas.controls))

    def test_loop_requires_local_text_and_an_authored_selection(self):
        from unity_story import validate_loops
        rows = [{"op": "AddTextLoop", "text": "a"},
                {"op": "StartTextLoop", "args": ["2","4","choice","0.25"], "to": 3},
                {"op": "Selection", "text": "choice", "to": 4}, {"op": "EndScenario"}]
        validate_loops(rows)
        for bad in (rows[1:], rows[:1], [{**rows[0], "text": ""}, *rows[1:]],
                    [rows[0], {**rows[1], "to": 4}, *rows[2:]],
                    [rows[0], dict(rows[1], args=["3","1","choice","1"]), *rows[2:]],
                    [rows[0], dict(rows[1], args=["0","1","choice","nan"]), *rows[2:]]):
            with self.assertRaises(ValueError):
                validate_loops(bad)
