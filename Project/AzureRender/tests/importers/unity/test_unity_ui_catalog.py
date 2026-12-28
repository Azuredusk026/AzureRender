"""Optional master-data readers and state icon mappings."""
from pathlib import Path
from types import SimpleNamespace
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_ui_catalog import bind_catalog, catalog_sprites, extra_options, reading_body, reading_views


class CatalogTests(unittest.TestCase):
    def setUp(self):
        self.spec = {"groups": "groups", "entries": "lines", "level": 3, "command": "0",
                     "categories": {"regular": ["1"]}}
        self.labels = {"t": {"zh-Hans": "标题", "en": "Title"},
                       "s": {"en": "Subtitle"}, "line": {"zh-Hans": "你好", "en": "Hi"}}
        self.groups = [dict(ID="test", TitleLocalizationID="t", SubtitleLocalizationID="s",
                            Scenario="1", UnlockLevel="3", UnlockStoryEpisode="None",
                            ContentType="None", PlayTiming="None")]
        self.entries = [dict(Command="0", ScenarioGroupID="test", LocalizationID="line")]
        self.master = [{"name": k, "objects": [{"data": {"Items": v}}]}
                       for k, v in (("groups", self.groups), ("lines", self.entries))]

    def test_collect_only_available_localized_text_in_order(self):
        for field, value in (("Scenario", "2"), ("UnlockLevel", "4"), ("ContentType", "extra"),
                             ("PlayTiming", "exit"), ("UnlockStoryEpisode", "3")):
            self.groups.append(dict(self.groups[0], **{field: value}))
        self.entries.append(dict(self.entries[0], Command="1"))
        self.entries.append(dict(self.entries[0], LocalizationID="s"))
        chapters = reading_views(self.master, self.spec, self.labels)
        chapter, = chapters["regular"]
        self.assertEqual([line["zh-Hans"] for line in chapter["lines"]], ["你好", "Subtitle"])
        self.assertEqual(chapter["title"]["en"], "Title")

    def test_reject_unknown_keys_and_empty_categories(self):
        self.entries[0]["LocalizationID"] = "ui_missing"
        with self.assertRaisesRegex(ValueError, "Missing local text"):
            reading_views(self.master, self.spec, self.labels)
        self.groups.clear()
        with self.assertRaisesRegex(ValueError, "Empty reading category"):
            reading_views(self.master, self.spec, self.labels)

    def test_chapter_heading_has_its_own_wrapping_row(self):
        chapters = reading_views(self.master, self.spec, self.labels)
        canvas = SimpleNamespace(css=[], options={"chapters": chapters})
        panel = {}
        html = reading_body(canvas, panel, "regular", "unity-log")
        self.assertEqual(panel["chapters"], chapters["regular"])
        self.assertIn('id="unity-log-heading"', html)
        self.assertIn("display:block;width:100%", canvas.css[0])
        self.assertIn("#unity-log-heading", canvas.css[0])
        self.assertIn("word-break:break-word", canvas.css[1])
        self.assertIn("overflow:auto", canvas.css[2])

    def test_fixed_badges_are_derived_from_initial_choice(self):
        spec = {"catalog": {}, "collection": "items", "index": "key", "choices": ["2", "1"], "initial": 2,
                "fields": {"12": "sprite"}, "fixed": {"13": "12"}}
        rows = [{"key": "1", "sprite": "one"}, {"key": "2", "sprite": "two"}]
        with patch("unity_ui_catalog.external", return_value=SimpleNamespace(data={"items": rows})):
            options = extra_options(None, [], {"imageSets": spec})
            rows.append(rows[0])
            with self.assertRaisesRegex(ValueError, "single catalog"):
                extra_options(None, [], {"imageSets": spec})
        canvas = SimpleNamespace(options=options, resolver=lambda value: value + ".png")
        initial, catalog = catalog_sprites(canvas)
        self.assertEqual(initial, {"12": "one.png", "13": "one.png"})
        self.assertEqual(catalog, [{"12": "two.png"}, {"12": "one.png"}])
        canvas.status_images = catalog
        canvas.controls = [{"id": "12", "graphic": {"texture": "one.png"}}, {"id": "13", "texture": "one.png"}]
        def required(key, ids):
            if key not in ids:
                raise ValueError("Missing image control")
            return key
        view = {}
        bind_catalog(canvas, view, {"12", "13"}, required)
        self.assertEqual(view["imageSets"]["choices"][0], {"12-graphic": "assets:/two.png"})
        canvas.controls[0].pop("graphic")
        with self.assertRaisesRegex(ValueError, "Missing image"):
            bind_catalog(canvas, {}, {"12", "13"}, required)
        with patch.dict(spec, {"fixed": {"13": "99"}}):
            with self.assertRaisesRegex(ValueError, "Ambiguous status"):
                catalog_sprites(canvas)
        spec["initial"] = 0
        with self.assertRaisesRegex(ValueError, "Invalid initial"):
            catalog_sprites(canvas)
