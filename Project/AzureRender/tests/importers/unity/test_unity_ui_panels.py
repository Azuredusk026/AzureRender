"""Exercise optional secondary panels through the public Canvas compiler."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_ui import compile_canvases


def obj(kind, **data):
    return SimpleNamespace(kind=kind, data=data)


class PanelTests(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.out = Path(root.name)
        self.docs = {
            "1": obj("GameObject", m_Name="Root"), "2": obj("RectTransform", m_GameObject={"fileID": "1"}),
            "3": obj("Canvas", m_GameObject={"fileID": "1"}),
            "4": obj("GameObject", m_Name="Open"), "5": obj("Button", m_GameObject={"fileID": "4"}),
            "6": obj("RectTransform", m_GameObject={"fileID": "4"}, m_Father={"fileID": "2"}),
            "7": obj("GameObject", m_Name="Sheet", m_IsActive="0"),
            "8": obj("RectTransform", m_GameObject={"fileID": "7"}, m_Father={"fileID": "2"}),
            "9": obj("GameObject", m_Name="Eye"), "10": obj("Button", m_GameObject={"fileID": "9"}),
            "11": obj("RectTransform", m_GameObject={"fileID": "9"}, m_Father={"fileID": "2"})}

    def compile(self, panel, **fields):
        options = {"panels": {"hide": "9", "groups": ["4"]}, "menus": [
            {"source": "7", "trigger": "4", "title": "Panel", "panel": panel, "items": []}]}
        options["panels"].update(fields)
        mount = compile_canvases(self.docs, self.out, presentation=options)[0]
        markup = (self.out / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
        table = json.loads((self.out / "unity-canvas-000-1.azluadata").read_text(encoding="utf-8"))
        return mount, markup, table["value"]

    def test_memo_and_lists_are_hidden_until_requested(self):
        _, rml, view = self.compile({"kind": "memo", "slot": "memo"})
        self.assertIn('id="unity-7" class="unity-menu" style="display:none"', rml)
        self.assertIn('<textarea id="unity-7-input"', rml)
        self.assertEqual(view["panels"]["hide"], "unity-9")
        self.assertEqual(view["menus"][0]["panel"]["slot"], "memo")
        self.assertTrue((self.out / "unity-panels.lua").exists())
        mount, rml, view = self.compile({"kind": "list", "slot": "todo", "limit": 4})
        self.assertIn('id="unity-7-input"', rml)
        self.assertIn("ui.click:unity-7-row-4", mount["actions"])
        self.assertNotIn("ui.click:unity-7-row-5", mount["actions"])

    def test_month_reserves_six_rows_and_has_no_text_field(self):
        _, rml, _ = self.compile({"kind": "month"})
        self.assertIn('id="unity-7-day-42"', rml)
        self.assertNotIn('id="unity-7-input"', rml)

    def test_bad_bindings_and_invalid_slots_are_rejected(self):
        for panel in ({"kind": "memo", "slot": "../bad"}, {"kind": "list", "slot": "list", "limit": 18},
                      {"kind": "memo", "slot": None}, {"kind": "list", "slot": "a", "daily": "false"},
                      {"kind": "unknown"}):
            with self.subTest(panel=panel), self.assertRaises(ValueError):
                self.compile(panel)
        with self.assertRaises(ValueError):
            self.compile({"kind": "month"}, groups=["9"])
        with self.assertRaises(ValueError):
            self.compile({"kind": "month"}, groups=[])
        with self.assertRaises(ValueError):
            self.compile({"kind": "month"}, groups=["4", "4"])
        with self.assertRaises(ValueError):
            self.compile({"kind": "month"}, hide="4x")


if __name__ == "__main__":
    unittest.main()
