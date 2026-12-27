import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_ui import compile_canvases


def obj(kind, data):
    return SimpleNamespace(kind=kind, data=data)


class UnityUiCompilerTests(unittest.TestCase):
    def test_canvas_exports_rml_css_and_control_manifest(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"},
                                        "m_AnchorMin": {"x": 0, "y": 0}, "m_AnchorMax": {"x": 1, "y": 1},
                                        "m_AnchoredPosition": {"x": 0, "y": 0}, "m_SizeDelta": {"x": 0, "y": 0}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Play", "m_IsActive": "1"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"},
                                        "m_AnchorMin": {"x": .5, "y": .5}, "m_AnchorMax": {"x": .5, "y": .5},
                                        "m_AnchoredPosition": {"x": 10, "y": -20}, "m_SizeDelta": {"x": 120, "y": 40}}),
            "6": obj("Button", {"m_GameObject": {"fileID": "4"}, "m_Interactable": "1", "m_OnClick": {}}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            first = compile_canvases(docs, output)
            second = compile_canvases(docs, output)
            self.assertEqual(first, second)
            self.assertEqual(len(first), 1)
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertIn("unity-4", rml)
            self.assertIn("button", rml)
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text(encoding="utf-8"))
            self.assertEqual(controls["controls"][1]["kind"], "button")

    def test_inactive_parent_and_disabled_component_are_omitted(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}, "m_Enabled": "1"}),
            "4": obj("GameObject", {"m_Name": "Hidden", "m_IsActive": "0"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Text", {"m_GameObject": {"fileID": "4"}, "m_Enabled": "1", "m_text": "hidden"}),
            "7": obj("GameObject", {"m_Name": "Disabled", "m_IsActive": "1"}),
            "8": obj("RectTransform", {"m_GameObject": {"fileID": "7"}, "m_Father": {"fileID": "2"}}),
            "9": obj("Image", {"m_GameObject": {"fileID": "7"}, "m_Enabled": "0"}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output)
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text(encoding="utf-8"))
            self.assertNotIn("hidden", rml)
            self.assertIn('id="unity-7" class="unity-container"', rml)
            self.assertEqual([item["kind"] for item in controls["controls"]], ["container", "container"])


if __name__ == "__main__":
    unittest.main()
