import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from route_evidence import catalog_rows, paths, line_coverage


class RoutePlanning(unittest.TestCase):
    def test_series_shortcuts_do_not_duplicate_the_first_chapter(self):
        master = {"chapters": [{"id": name} for name in ["a", "b", "empty"]]}
        spec = dict(shelves=dict(books=dict(chapters=[1, 2]), series=dict(selectSeries=True, chapters=[1])),
                    excluded=["empty"])
        self.assertEqual([q["id"] for q in catalog_rows(master, spec)], ["a", "b"])
        spec["shelves"]["books"]["chapters"] = [2]
        with self.assertRaisesRegex(ValueError, "coverage"):
            catalog_rows(master, spec)

    def test_empty_and_unlocalized_are_separate_from_silent_punctuation(self):
        master = dict(chapters=[
            dict(id="empty", rows=[]), dict(id="gesture", rows=[dict(op="VoiceText", line=1)]),
            dict(id="book", rows=[dict(op="Text", line=2, text="pause"), dict(op="Text", line=3, text="talk")])],
            text={"pause": {"en": "...", "zh": "……"}, "talk": {"en": "Yes"}},
            voices={"talk": "assets:/cue.ogg"})
        cfg = dict(excluded=["empty", "gesture"])
        found = line_coverage(master, cfg)
        self.assertEqual(found["excludedReasons"], {"empty": "noRows", "gesture": "noLocalizedLine"})
        self.assertEqual(found["unvoicedLines"], {2: "pause"})
        self.assertEqual(found["spokenLines"], 1)
        master["voices"].clear()
        with self.assertRaisesRegex(ValueError, "voice.+talk"):
            line_coverage(master, cfg)
        master["voices"]["talk"] = "assets:/cue.ogg"
        cfg["excluded"].append("book")
        with self.assertRaisesRegex(ValueError, "Excluded.+book"):
            line_coverage(master, cfg)

    def test_repeat_selection_visits_only_unused_choices(self):
        book = dict(id="quiz", rows=[
            dict(op="TutorialSelection", line=1, args=["", "more"], to=3),
            dict(op="TutorialSelection", line=2, args=["", "finish"], to=4),
            dict(op="Jump", line=3, to=1), dict(op="EndScenario", line=4)])
        lines, picks = set(), set()
        self.assertEqual([p["trace"] for p in paths(book, lines, picks)], [[1, 2], [2]])
        self.assertEqual((lines, picks), ({1, 2, 3, 4}, {1, 2}))
        book["rows"][2]["to"] = 3
        with self.assertRaisesRegex(ValueError, "cycle"):
            list(paths(book, set(), set()))

    def test_date_gate_uses_both_inclusive_endpoints_and_both_outside_seconds(self):
        book = dict(id="event", rows=[
            dict(op="IfBetweenDateTime", line=1, args=["20261231000000~20261231235959"], to=2, otherwise=3),
            dict(op="EndScenario", line=2), dict(op="EndScenario", line=3)])
        lines = set()
        self.assertEqual({r["stamp"] for r in paths(book, lines, set())},
                         {"20261230235959", "20261231000000", "20261231235959", "20270101000000"})
        self.assertEqual(lines, {1, 2, 3})
