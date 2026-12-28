"""Prove the HUD diagnostics distinguish broad occlusion from fine glyphs or scenery."""
from pathlib import Path
import tempfile
import unittest

import numpy as np


class HudPixelTests(unittest.TestCase):
    def test_mask_preserves_targets_but_overrides_explicit_image_opacity(self):
        from hud_evidence import undrawn_canvas
        src = (b'<rml><body><div id="main"><button id="go" data-action="go">'
               b'<img style="opacity:1;transform:scale(-1,1);" src="a.png" />'
               b'<img src="b.png" /></button><div id="menu" style="display:none">Example</div>'
               b'</div></body></rml>')
        masked = undrawn_canvas(src)
        self.assertEqual(masked.count(b'opacity:0;display:none;'), 2)
        self.assertIn(b'transform:scale(-1,1);', masked)
        self.assertIn(b'id="go" data-action="go"', masked)
        self.assertIn(b'id="menu" style="opacity:0;display:none"', masked)
        self.assertNotIn(b'opacity:1', masked)
        with self.assertRaises(ValueError):
            undrawn_canvas(b"<html></html>")

    def test_flat_area_requires_all_channels_and_counts_only_changed_overlay_pixels(self):
        from hud_evidence import compare
        world = np.full((80, 100, 3), 135, dtype=np.uint8)
        world[:12, :12] = (0, 0, 0)
        hud = world.copy()
        hud[10:27, 30:60] = (6, 7, 14)
        hud[40:43, 45:96] = (0, 0, 0)
        hud[50:75, 65:95] = (2, 3, 65)
        hud[49, 45] += 1
        result = compare(hud, world, (6, 7, 14))
        self.assertEqual(result["targetPixels"], 510)
        self.assertEqual(result["targetOverlayPixels"], 510)
        self.assertEqual(compare(hud, world)["targetOverlayPixels"], 153)
        self.assertEqual(result["flatDarkOverlayPixels"], 510)
        self.assertEqual(result["unchangedPixels"], 8000 - 510 - 153 - 750)
        self.assertEqual(result["exactBackgroundPixels"], 8000 - 510 - 153 - 750 - 1)
        self.assertLess(result["centerUnchangedPct"], 100)

    def test_a_clean_center_and_a_one_pixel_border_do_not_create_a_dark_block(self):
        from hud_evidence import compare
        world = np.full((40, 50, 3), 250, dtype=np.uint8)
        hud = world.copy()
        hud[:, -1, :] = 0
        result = compare(hud, world)
        self.assertEqual(result["flatDarkOverlayPixels"], 0)
        self.assertEqual(result["centerUnchangedPct"], 100)
        self.assertEqual(result["unchangedPct"], 98)
        with self.assertRaises(ValueError):
            compare(hud, world[1:])

    def test_fade_requires_actual_transmission_and_a_matching_backdrop(self):
        from hud_evidence import compare
        world = np.full((48, 80, 3), (35, 57, 99), dtype=np.uint8)
        fade = np.full((32, 160, 4), (0, 0, 0, 239), dtype=np.uint8)
        hud = world.copy()
        hud[32:] = (4, 9, 22)
        hud[:10, :10] = (4, 9, 22)
        result = compare(hud, world, bottom=fade)
        self.assertEqual(result["flatDarkOverlayPixels"], 1380)
        self.assertEqual(result["bottomComposite"]["matchedPixels"], 1280)
        self.assertEqual(result["unexplainedFlatDarkPixels"], 100)
        hud[32:] = 0
        self.assertEqual(compare(hud, world, bottom=fade)["unexplainedFlatDarkPixels"], 1380)
        fade[:, :, 3] = 255
        self.assertEqual(compare(hud, world, bottom=fade)["unexplainedFlatDarkPixels"], 1380)
        fade[:, :, 3] = 239
        hud[32:] = (4, 9, 22)
        fade[:, :, 0] = 22
        self.assertEqual(compare(hud, world, bottom=fade)["unexplainedFlatDarkPixels"], 1380)
        with self.assertRaises(ValueError):
            compare(hud, world, bottom=fade[:, :, :3])

    def test_scattered_target_pixels_are_checked_without_treating_them_as_rectangles(self):
        from hud_evidence import compare
        world = np.full((48, 80, 3), (35, 57, 99), dtype=np.uint8)
        world[2, 2] = (4, 9, 22)
        hud = world.copy()
        hud[12, 20] = (4, 9, 22)
        hud[40, 55:60] = (4, 9, 22)
        fade = np.full((32, 160, 4), (0, 0, 0, 239), dtype=np.uint8)
        result = compare(hud, world, (4, 9, 22), fade)
        self.assertEqual(result["targetPixels"], 7)
        self.assertEqual(result["targetOverlayPixels"], 6)
        self.assertEqual(result["targetComposite"]["matchedPixels"], 5)
        self.assertEqual(result["flatDarkOverlayPixels"], 0)

    def test_invisible_labels_and_unsupported_characters_are_checked(self):
        from hud_evidence import text_audit
        font = Path(__file__).resolve().parents[3] / "assets_public/fonts/NotoSansCJKsc-Regular.otf"
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "demo.rml"
            path.write_text('<div style="display:none">ui_test</div><span>等级</span>', encoding="utf-8")
            audit = text_audit([path], {"labels": {"a": {"zh-Hans": "笔记", "en": "Note"}}}, font)
            self.assertEqual(audit["rawKeys"], ["ui_test"])
            self.assertEqual(audit["missingGlyphs"], [])
            panel = {"chapters": [{"lines": [{"en": "Read", "zh-Hans": "第一个ui_invalid□"}]}]}
            found = text_audit([path], {"menus": [{"panel": panel}]}, font)
            self.assertEqual(found["rawKeys"], ["ui_invalid", "ui_test"])
            self.assertIn("U+25A1", found["missingGlyphs"])
            for code in ("ru", "ko", "pt-BR", "ja", "zh-Hant"):
                audit = text_audit([path], {"labels": {"x": {code: "ui_key□"}}}, font)
                self.assertIn("ui_key", audit["rawKeys"])
                self.assertIn("U+25A1", audit["missingGlyphs"])
            self.assertIn("U+10FFFF", text_audit([path], {"labels": {"a": {"en": "\U0010ffff"}}}, font)["missingGlyphs"])
            path.write_text('<input id="ui_internal" placeholder="ui_hint" value="□" />', encoding="utf-8")
            form = text_audit([path], {}, font)
            self.assertEqual(form["rawKeys"], ["ui_hint"])
            self.assertIn("U+25A1", form["missingGlyphs"])


if __name__ == "__main__":
    unittest.main()
