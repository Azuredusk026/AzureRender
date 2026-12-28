import sys
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_preferences import form_fields, mount_preferences


class PreferenceTests(unittest.TestCase):
    def test_build_from_available_save_fields_and_link_to_native_components(self):
        declarations = [{"name": k, "type": t} for k,t in
                        [("Focus", "int"), ("Weekday", "DayOfWeek"), ("Language", "Locale"),
                         ("Detail", "Quality"), ("Scale", "int"), ("NotAvailable", "bool")]]
        spec = [["general", "tab_title", [
            ["Focus", "speed", "foreground"], ["Weekday", "week", "weekday"],
            ["Language", "languages", "language"], ["Detail", "details", "quality"], ["Scale", "render", "scale"]]]]
        fields = form_fields(spec, declarations, ["ko", "en"], "ko")
        by = {e["id"]: e for e in fields}
        self.assertEqual(by["Focus"]["hi"], 250)
        self.assertEqual(by["Language"]["choices"], ["ko", "en"])
        self.assertEqual(by["Language"]["initial"], "ko")
        self.assertEqual(by["Detail"]["slot"], "render-quality")
        self.assertEqual(by["Scale"]["target"], "azure.scene-sampling")
        self.assertNotIn("NotAvailable", by)
        self.assertEqual(by["Weekday"]["choices"], list(range(7)))
        node = {"components": {}}
        mount_preferences(node, fields)
        self.assertEqual(node["components"]["azure.scene-sampling"]["data"]["scalePercent"], 100)
        self.assertEqual(node["components"]["azure.window-presentation"]["data"]["activeFrameRate"], 60)
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            form_fields(spec + spec, declarations, ["ko", "en"], "ko")
        with self.assertRaisesRegex(ValueError, "Focus"):
            form_fields(spec, declarations[1:], ["ko", "en"], "ko")
        with self.assertRaisesRegex(ValueError, "locale"):
            form_fields(spec, declarations, ["ko"], "fr")

    def test_compiled_menu_is_bound_to_the_native_canvas_owner(self):
        from types import SimpleNamespace
        from tempfile import TemporaryDirectory
        from unity_ui_text import LocalizedText
        from unity_ui_actions import compile_menus, mount_canvas
        import json
        labels = {k: {"ko": k + "-ko", "en": k + "-en"} for k in ("tab", "heading", "limit")}
        options = {"locale": "ko", "strings": labels,
                   "menus": [{"source": "custom", "title": "heading", "trigger": "launch",
                              "form": "preferences", "items": []}],
                   "masterCatalog": {"table": "assets:/catalog.azluadata"},
                   "master": {"languages": ["ko", "en"], "settings": [{"name": "Limit", "type": "int"}]},
                   "account": {"slot": "account", "level": "number"},
                   "preferences": {"tabs": [["display", "tab", [["Limit", "limit", "foreground"]]]]}}
        canvas = SimpleNamespace(controls=[{"id": "unity-launch", "kind": "button"},
                                           {"id": "unity-number", "kind": "text"}],
                                 css=[], options=options, text=LocalizedText(options),
                                 objects={"custom": SimpleNamespace(data={"m_Name": "Panel"})})
        with TemporaryDirectory() as temp:
            markup, entry = compile_menus(canvas, Path(temp), "test")
            view = json.loads((Path(temp)/"test.azluadata").read_text(encoding="utf8"))["value"]
            self.assertEqual(view["account"], {"slot": "account", "level": "unity-number"})
            self.assertEqual(view["preferences"]["fields"][0]["role"], "foreground")
            self.assertIn("limit-ko", markup)
            self.assertIn('data-action="ui.click:unity-custom-Limit-next"', markup)
            self.assertIn("ui.click:unity-custom-Limit-prev", entry["actions"])
            self.assertEqual(len(entry["actions"]), len(set(entry["actions"])))
            self.assertFalse(canvas.controls[-1]["initiallyVisible"])
            node = {}
            mount_canvas(node, dict(entry, rml="assets:/test.rml"))
            self.assertIn("azure.window-presentation", node["components"])
            libs = json.loads((Path(temp)/"test.azlualibs").read_text(encoding="utf8"))
            self.assertIn("assets:/runtime-progress.lua", libs["libraries"])
            self.assertIn("assets:/runtime-preferences.lua", libs["libraries"])
            self.assertIn("assets:/unity-account.lua", libs["libraries"])

    def test_inline_text_keeps_user_angle_brackets_and_cleans_tmp_markup(self):
        from unity_ui_text import localization_table
        row = {"ID": "heading", "Pt": '\ufeff<link="to"><color=white>Oi</color></link>'
                                      '<sprite name="external"> 2 < 3', "En": "<nickname>"}
        result = localization_table([{"objects": [{"data": {"entries": [row]}}]}])
        self.assertEqual(result["heading"], {"pt-BR": "Oi 2 < 3", "en": "<nickname>"})
        self.assertTrue(row["Pt"].startswith("\ufeff"))
