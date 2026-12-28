import json
from pathlib import Path
from types import SimpleNamespace
import sys
import tempfile
import unittest
from unittest.mock import patch


TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_ui import compile_canvases


def node(kind, **data):
    return SimpleNamespace(kind=kind, data=data)


class TimerViews(unittest.TestCase):
    def test_configured_button_owns_clear_child_hit_areas_but_not_authored_actions(self):
        docs = {"1": node("GameObject", m_Name="Canvas"),
                "2": node("RectTransform", m_GameObject={"fileID": "1"}),
                "3": node("Canvas", m_GameObject={"fileID": "1"}),
                "4": node("GameObject", m_Name="Header"),
                "5": node("RectTransform", m_GameObject={"fileID": "4"}, m_Father={"fileID": "2"}),
                "6": node("GameObject", m_Name="Step"),
                "7": node("RectTransform", m_GameObject={"fileID": "6"}, m_Father={"fileID": "5"}),
                "8": node("Button", m_GameObject={"fileID": "6"})}
        for i, events in (("10", []), ("20", [{}])):
            owner = {"fileID": i}
            docs[i] = node("GameObject", m_Name="Nested")
            docs[i+"1"] = node("RectTransform", m_GameObject=owner, m_Father={"fileID": "7"})
            docs[i+"2"] = node("Image", m_GameObject=owner, m_Color={"a": "0"})
            docs[i+"3"] = node("Button", m_GameObject=owner, m_OnClick={"m_PersistentCalls": {"m_Calls": events}})
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for options, expected in (({}, "button"), ({"summaries": {"4": {"buttons": ["6"]}}}, "image")):
                compile_canvases(docs, output, presentation=options)
                controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text())["controls"]
                kinds = {c["id"]: c["kind"] for c in controls}
                self.assertEqual(kinds["unity-10"], expected)
                self.assertEqual(kinds["unity-6"], "button")
                self.assertEqual(kinds["unity-20"], "button")

    def test_initially_hidden_inactive_state_is_mounted_without_its_unrelated_sibling(self):
        docs = {"1": node("GameObject", m_Name="Canvas"),
                "2": node("RectTransform", m_GameObject={"fileID": "1"}),
                "3": node("Canvas", m_GameObject={"fileID": "1"}),
                "4": node("GameObject", m_Name="Counting", m_IsActive="0"),
                "5": node("RectTransform", m_GameObject={"fileID": "4"}, m_Father={"fileID": "2"}),
                "6": node("GameObject", m_Name="Other", m_IsActive="0"),
                "7": node("RectTransform", m_GameObject={"fileID": "6"}, m_Father={"fileID": "2"}),
                "8": node("GameObject", m_Name="Pause"),
                "9": node("RectTransform", m_GameObject={"fileID": "8"}, m_Father={"fileID": "5"}),
                "10": node("Button", m_GameObject={"fileID": "8"})}
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output, presentation={"initiallyHidden": ["4"]})
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text())["controls"]
            self.assertEqual([c["source"] for c in controls], ["1", "4", "8"])
            self.assertEqual([c["initiallyVisible"] for c in controls], [True, False, False])
            rml = (output / "unity-canvas-000-1.rml").read_text()
            self.assertIn('id="unity-4" class="unity-container" style="display:none"', rml)
            self.assertIn('data-action="ui.click:unity-8"', rml)
            self.assertNotIn("Other", rml)

    def test_timer_values_follow_original_text_and_reject_bad_ranges(self):
        from unity_timers import read_setting
        ui = SimpleNamespace(parts=lambda key: [node("TextMeshProUGUI", m_text="25\u200b")])
        item = {"text": "2", "up": "3", "down": "4", "min": 1, "max": 60}
        self.assertEqual(read_setting(ui, item)["value"], 25)
        with self.assertRaises(ValueError):
            read_setting(ui, dict(item, max=20))

    def test_cue_pairs_use_authored_codes_and_a_separate_stopped_source(self):
        from unity_timers import mount_chimes, timer_options
        rows = [{"SeSound": str(i), "AudioClip": f"clip{i}"} for i in (6, 3, 0)]
        master = [{"name": "S", "objects": [{"data": {"Cues": rows}}]}]
        config = {"timers": {"sounds": {"master": "S", "collection": "Cues", "pause": 6,
                                        "pairs": [{"start": 0, "finish": 3}]}}}
        with patch("unity_timers.publish_clip", side_effect=lambda p, out, ref, prefix: {"asset": ref}):
            options = timer_options(None, master, None, config)
        self.assertEqual(options["chimes"]["pairs"], [{"start": "clip0", "finish": "clip3"}])
        self.assertEqual(options["chimes"]["pause"], "clip6")
        nodes = [{"id": "unity-playlist", "components": {}}]
        for _ in range(2):
            mount_chimes(nodes, options)
        self.assertEqual(len(nodes), 2)
        self.assertEqual(nodes[0]["components"], {})
        self.assertFalse(nodes[1]["components"]["azure.audio-source"]["data"]["autoplay"])
        rows.append(rows[0])
        with self.assertRaises(ValueError):
            timer_options(None, master, None, config)


if __name__ == "__main__":
    unittest.main()
