"""Reject drift between mounted tables and a Lua service replay."""
from pathlib import Path
import unittest
from unittest.mock import Mock

from catalog_evidence import Catalog, literal


def fixture():
    data = Catalog.__new__(Catalog)
    data.master = {"environments": [{"key": "Noon", "window": 9}, {"key": "Wind", "window": 3}],
                   "loops": [], "events": []}
    data.view = {"scenery": {"periods": {"Noon": "noon"}},
                 "skyViews": {"selector": "s", "targets": {"Noon": 0, "Wind": 1}},
                 "lighting": {"selector": "l", "targets": {"noon": {"index": 0}}}}
    data.scene = {"nodes": [{"id": "leaf", "components": {"azure.renderable": {}}}],
                  "lightingVariants": {
                      "selector": "l", "entries": [{"lightingScenario": {"preset": "noon"}}],
                      "skyViews": {"selector": "s", "entries": [
                          {"name": "Noon", "activeNodes": []}, {"name": "Wind", "activeNodes": ["leaf"]}]}}}
    return data


class Evidence(unittest.TestCase):
    def test_bindings_use_the_published_order_and_check_every_renderer(self):
        data = fixture()
        self.assertTrue(data.bindings()["leaf"]["azure.renderable"])
        data.scene["lightingVariants"]["skyViews"]["entries"].reverse()
        with self.assertRaisesRegex(ValueError, "Sky selector"):
            data.bindings()
        data = fixture()
        data.scene["nodes"][0]["components"].clear()
        with self.assertRaisesRegex(ValueError, "Unbound"):
            data.bindings()
        data = fixture()
        data.view["scenery"]["periods"]["Noon"] = "wrong"
        with self.assertRaisesRegex(ValueError, "Lighting selector"):
            data.bindings()

    def test_source_mode_is_explicit_and_cannot_mask_stale_libraries(self):
        data = fixture()
        data.libraries, data.hashes = set(), {}
        data.asset = Mock(spec=Path, return_value=Path(__file__))
        with self.assertRaisesRegex(ValueError, "unmounted"):
            data.runtime("progress")
        data.asset.assert_not_called()
        data.libraries.add("assets:/runtime-progress.lua")
        with self.assertRaisesRegex(ValueError, "Outdated"):
            data.runtime("progress")
        self.assertIn("Progress.open", data.runtime("progress", published=False))

    def test_project_strings_stay_inside_a_literal(self):
        self.assertEqual(literal(['"\n\\\x00雪', False, 0]), r'{"\034\010\092\000雪",false,0}')
        with self.assertRaises(ValueError):
            literal(float("nan"))

    def test_companion_must_match_both_table_bindings_and_published_script(self):
        data = fixture()
        data.libraries, data.hashes = {"assets:/runtime-actor.lua"}, {}
        data.asset = Mock()
        original = data.runtime("actor", published=False).removeprefix("do\n").removesuffix("\nend\n")
        data.asset.return_value.read_text.return_value = original
        data.master["departures"] = {"interval": 200}
        with self.assertRaisesRegex(ValueError, "actor binding"):
            data.runtime("actor")
        data.view["actor"] = {"departures": {"base": {}}}
        with self.assertRaisesRegex(ValueError, "Outdated"):
            data.runtime("actor")
        compiled = data.runtime("actor", published=False)
        data.asset.return_value.read_text.return_value = compiled.removeprefix("do\n").removesuffix("\nend\n")
        self.assertIn("function Departures.open", data.runtime("actor"))
        data.view["actor"]["cycle"] = {"rows": {"a": {}}}
        with self.assertRaisesRegex(ValueError, "Outdated"):
            data.runtime("actor")
        activity = data.runtime("actor", published=False)
        self.assertTrue(activity.startswith(compiled.removesuffix("\nend\n")))
        self.assertIn("function Activities.open", activity)
