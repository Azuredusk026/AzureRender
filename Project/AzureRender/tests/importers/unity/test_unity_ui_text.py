import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace


TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_ui import compile_canvases
from unity_ui_text import LocalizedText, localization_table


def obj(kind, data):
    return SimpleNamespace(kind=kind, data=data)


class LocalizedUiTests(unittest.TestCase):
    def test_bilingual_table_uses_original_columns_and_reports_conflicts(self):
        rows = [{"ID": "ui_title", "ZhHans": "海风 & 晴天", "En": "Sea & Sky"},
                {"ID": "ui_missing_en", "ZhHans": "咖啡", "En": ""},
                {"ID": "unrelated", "price": "2"}]
        master = [{"objects": [{"data": {"rows": rows}}]}]
        table = localization_table(master)
        self.assertEqual(set(table), {"ui_title", "ui_missing_en"})
        labels = LocalizedText({"strings": table, "locale": "en"})
        self.assertEqual(labels.bind("title", "ui_title"), "Sea & Sky")
        self.assertEqual(labels.bind("next", "ui_missing_en"), "咖啡")
        self.assertEqual(labels.bind("unknown", "ui_bad"), "")
        self.assertEqual(labels.missing, {"ui_bad"})
        no_table = LocalizedText({"locale": "zh-Hans", "strings": {}})
        self.assertEqual(no_table.bind("label", "ui_no_rows"), "")
        self.assertEqual(no_table.missing, {"ui_no_rows"})
        rows.append({"ID": "ui_title", "En": "Conflict"})
        with self.assertRaisesRegex(ValueError, "Conflicting localization"):
            localization_table(master)

    def test_chinese_and_english_are_bound_before_first_frame(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Canvas"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Title"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Text", {"m_GameObject": {"fileID": "4"}, "m_Text": "ui_title\u200b"}),
        }
        table = {"ui_title": {"zh-Hans": "茶 & 咖啡", "en": "Tea & Coffee"}}
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for locale, expected in (("zh-Hans", "茶 &amp; 咖啡"), ("en", "Tea &amp; Coffee")):
                result = compile_canvases(docs, output, presentation={"locale": locale, "strings": table})[0]
                rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
                css = (output / "unity-canvas-000-1.rcss").read_text(encoding="utf-8")
                self.assertIn(expected, rml)
                self.assertNotIn("ui_title", rml)
                self.assertNotIn("\u200b", rml)
                self.assertIn("Noto Sans CJK SC", css)
                self.assertEqual(result["localization"]["missing"], [])
                self.assertEqual(result["localization"]["bound"], 1)

    def test_menu_title_choices_and_text_share_one_translation_set(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Bar"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Select"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Button", {"m_GameObject": {"fileID": "4"}}),
            "7": obj("GameObject", {"m_Name": "Menu", "m_IsActive": "0"}),
        }
        options = {"locale": "zh-Hans", "strings": {
            "ui_head": {"zh-Hans": "设置", "en": "Settings"},
            "ui_en": {"zh-Hans": "英语", "en": "English"},
            "ui_ignored": {"zh-Hans": "其他", "en": "Other"}},
            "menus": [{"source": "7", "trigger": "4", "title": "ui_head",
                       "items": [{"id": "en", "label": "ui_en", "op": "locale", "value": "en"}]}]}
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            descriptor = compile_canvases(docs, output, presentation=options)[0]
            view = json.loads((output / Path(descriptor["table"]).name).read_text(encoding="utf-8"))["value"]
            self.assertEqual(view["locale"], "zh-Hans")
            self.assertEqual(set(view["labels"]), {"unity-7-title", "unity-en"})
            self.assertEqual(view["labels"]["unity-en"]["en"], "English")
            rml = (output / Path(descriptor["rml"]).name).read_text(encoding="utf-8")
            self.assertIn("设置", rml)
            self.assertIn("英语", rml)
            self.assertNotIn("ui_", rml)
