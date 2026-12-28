"""RmlUi opacity on an image replaces its inherited opacity."""
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_ui import compile_canvases


def compile_hud(outer, inner, sprite):
    def component(kind, owner=None, **props):
        if owner:
            props["m_GameObject"] = {"fileID": owner}
        return SimpleNamespace(kind=kind, data=props)

    docs = {
        "1": component("GameObject", m_Name="Screen"),
        "2": component("RectTransform", "1"),
        "3": component("Canvas", "1"),
        "4": component("CanvasGroup", "1", m_Alpha=outer),
        "5": component("GameObject", m_Name="Music"),
        "6": component("RectTransform", "5", m_Father={"fileID": "2"}),
        "7": component("CanvasGroup", "5", m_Alpha=inner),
        "8": component("Image", "5", m_Color={"a": sprite}, m_Sprite={"fileID": "22"}),
        "9": component("Button", "5", m_Interactable=1),
        "10": component("GameObject", m_Name="Caption"),
        "11": component("RectTransform", "10", m_Father={"fileID": "6"}),
        "12": component("Text", "10", m_text="Play"),
    }
    with tempfile.TemporaryDirectory() as folder:
        out = Path(folder)
        compile_canvases(docs, out, lambda _: "sprite.png")
        stem = out / "unity-canvas-000-1"
        markup = stem.with_suffix(".rml").read_text(encoding="utf-8")
        css = stem.with_suffix(".rcss").read_text(encoding="utf-8")
        rows = json.loads(stem.with_suffix(".controls.json").read_bytes())["controls"]
    return markup, css, rows


class CanvasAlpha(unittest.TestCase):
    def test_nested_opacity_reaches_image_without_dimming_caption_twice(self):
        markup, css, (_, button, label) = compile_hud(.25, .5, .5)
        self.assertEqual(button["canvasGroupAlpha"], .125)
        self.assertEqual(label["canvasGroupAlpha"], .125)
        self.assertEqual(button["graphic"]["alpha"], .5)
        self.assertRegex(markup, r'<img [^>]*opacity:0\.06250;')
        self.assertRegex(css, r'#unity-5\{[^}]*opacity:0\.12500;')
        self.assertTrue(button["initiallyVisible"])

    def test_zero_ancestor_suppresses_opaque_child_and_pointer(self):
        markup, css, (_, button, label) = compile_hud(0., .5, 1.)
        self.assertFalse(button["initiallyVisible"])
        self.assertFalse(label["initiallyVisible"])
        self.assertRegex(markup, r'<img [^>]*opacity:0\.00000;')
        self.assertIn(" disabled>", markup)
        self.assertRegex(css, r'#unity-5\{[^}]*pointer-events:none;')

    def test_unit_alpha_leaves_hover_and_restore_styles_inheritable(self):
        markup, _, _ = compile_hud(1., 1., 1.)
        self.assertNotIn("opacity:", re.search(r"<img [^>]*>", markup).group())
