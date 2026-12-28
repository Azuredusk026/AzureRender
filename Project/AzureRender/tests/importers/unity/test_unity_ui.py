import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import Mock

from PIL import Image

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from compile import Compiler
from unity_ui import compile_canvases
from unity_ui_actions import bind_actions, mount_canvas


def obj(kind, data):
    return SimpleNamespace(kind=kind, data=data)


class UnityUiCompilerTests(unittest.TestCase):
    def test_tiled_and_sliced_sprites_keep_borders_and_transparency(self):
        from unity_ui_sprites import render_patches
        source = Image.new("RGBA", (4, 3), (0, 0, 0, 0))
        source.paste((0, 45, 80, 190), (0, 0, 4, 1))
        source.putpixel((1, 1), (250, 230, 220, 95))
        source.putpixel((3, 2), (80, 70, 120, 255))
        data = {"m_Border": dict.fromkeys("xyzw", 1), "m_PixelsToUnits": 100}
        tiled = render_patches(source, data, ("tiled", 7, 4, True, 100))
        self.assertEqual(tiled.size, (7, 4))
        self.assertEqual([tiled.getpixel((x, 1))[3] for x in range(7)], [0, 95, 0, 95, 0, 95, 0])
        self.assertEqual(tiled.getpixel((6, 3))[3], 255)
        self.assertEqual(tiled.getpixel((4, 0))[3], 190)
        frame = render_patches(source, data, ("sliced", 8, 9, False, 100))
        self.assertIsNone(frame.crop((1, 1, 7, 8)).getbbox())
        self.assertEqual(frame.getpixel((7, 8))[3], 255)
        with self.assertRaises(ValueError):
            render_patches(source, data, ("tiled", 999999, 999999, True, 100))

    def test_collapsed_center_slices_sample_the_seam_without_losing_a_mask(self):
        from unity_ui_sprites import render_patches
        mask = Image.new("RGBA", (4, 4), (10, 20, 30, 220))
        mask.putpixel((3, 0), (255, 255, 255, 0))
        data = {"m_Border": dict.fromkeys("xyzw", 2), "m_PixelsToUnits": 100}
        result = render_patches(mask, data, ("sliced", 12, 10, True, 100))
        self.assertEqual(result.getpixel((11, 0))[3], 0)
        self.assertEqual(result.getpixel((6, 5))[3], 220)
        self.assertEqual(result.getpixel((8, 1))[3], 220)
        self.assertEqual(result.getpixel((11, 7))[3], 220)
        frame = render_patches(mask, data, ("sliced", 12, 10, False, 100))
        self.assertEqual(frame.getpixel((6, 5))[3], 0)
        self.assertEqual(frame.getpixel((11, 7))[3], 220)
        edge = {"m_Border": {"z": 4}}
        self.assertEqual(render_patches(mask, edge, ("sliced", 12, 4, True, 100)).getpixel((3, 1))[3], 220)

    def test_sprite_uses_atlas_subrect_and_restores_trimmed_alpha(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            texture = root / "atlas.png"
            image = Image.new("RGBA", (12, 8), (6, 7, 14, 255))
            image.paste((230, 70, 40, 96), (6, 1, 9, 3))
            image.putpixel((7, 1), (0, 0, 0, 0))
            image.save(texture)
            ref = {"guid": "a" * 32, "fileID": "21300000"}
            sprite = obj("Sprite", {
                "m_Rect": {"x": 0, "y": 0, "width": 6, "height": 5},
                "m_RD": {"texture": {"guid": "b" * 32, "fileID": "2800000"},
                         "textureRect": {"x": "6.076", "y": 5, "width": "2.848", "height": 2},
                         "textureRectOffset": {"x": "1.076", "y": 1}, "settingsRaw": "67"}})
            project = Mock()
            project.resolve.return_value = texture
            project.objects.return_value = {"21300000": sprite}
            project.read.return_value = texture.read_bytes()
            compiler = Compiler.__new__(Compiler)
            compiler.project, compiler.output = project, root
            compiler.ui_sprite_cache = {}
            first = compiler.ui_sprite(ref)
            with Image.open(root / first) as crop:
                self.assertEqual(crop.size, (6, 5))
                self.assertEqual(crop.getchannel("A").getbbox(), (1, 2, 4, 4))
                self.assertEqual(crop.getpixel((2, 2))[3], 0)
                self.assertEqual(crop.getpixel((1, 3)), (230, 70, 40, 96))
            # A second sprite of the same size must not alias the first crop.
            sprite.data["m_RD"].pop("textureRect")
            second = compiler.ui_sprite(dict(ref, guid="c" * 32))
            self.assertNotEqual(first, second)
            with Image.open(root / second) as crop:
                self.assertEqual(crop.getpixel((0, 0)), (6, 7, 14, 255))

    def test_missing_sprite_retains_hit_box_without_broken_texture(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Empty"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("Image", {"m_GameObject": {"fileID": "1"},
                               "m_Sprite": {"guid": "a" * 32, "fileID": "1"}}),
        }
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            compile_canvases(docs, root, lambda ref: None)
            rml = (root / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertIn('id="unity-1"', rml)
            self.assertNotIn("<img", rml)
            self.assertNotIn("unity://", rml)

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
            self.assertIn('type="text/rcss" href="unity-canvas-000-1.rcss"', rml)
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

    def test_canvas_group_state_is_inherited_by_children(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("CanvasGroup", {"m_GameObject": {"fileID": "1"}, "m_Alpha": "0.25",
                                         "m_Interactable": "0", "m_BlocksRaycasts": "0"}),
            "5": obj("GameObject", {"m_Name": "Action", "m_IsActive": "1"}),
            "6": obj("RectTransform", {"m_GameObject": {"fileID": "5"}, "m_Father": {"fileID": "2"}}),
            "7": obj("Button", {"m_GameObject": {"fileID": "5"}, "m_Interactable": "1"}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output)
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text(encoding="utf-8"))["controls"]
            button = controls[1]
            self.assertAlmostEqual(button["canvasGroupAlpha"], .25)
            self.assertFalse(button["canvasGroupInteractable"])
            self.assertFalse(button["canvasGroupBlocksRaycasts"])
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertIn('id="unity-5" class="unity-button"', rml)
            self.assertIn(" disabled>", rml)
            css = (output / "unity-canvas-000-1.rcss").read_text(encoding="utf-8")
            self.assertIn("opacity:0.25000", css)
            self.assertIn("pointer-events:none", css)

    def test_scaled_canvas_orders_layout_and_keeps_button_graphic(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Root"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"},
                                         "m_Children": [{"fileID": "9"}, {"fileID": "5"}]}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Right"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"},
                                         "m_SizeDelta": {"x": 100, "y": 80}}),
            "6": obj("Image", {"m_GameObject": {"fileID": "4"}, "m_Color": {"a": .5},
                               "m_Sprite": {"guid": "a" * 32, "fileID": "1"}}),
            "7": obj("Button", {"m_GameObject": {"fileID": "4"}, "m_OnClick": {}}),
            "8": obj("GameObject", {"m_Name": "Left"}),
            "9": obj("RectTransform", {"m_GameObject": {"fileID": "8"}, "m_Father": {"fileID": "2"},
                                         "m_SizeDelta": {"x": 100, "y": 80}}),
            "10": obj("CanvasGroup", {"m_GameObject": {"fileID": "1"}, "m_Alpha": ".5",
                                       "m_Interactable": "1", "m_BlocksRaycasts": "1"}),
            "11": obj("CanvasScaler", {"m_GameObject": {"fileID": "1"}, "m_UiScaleMode": 1,
                                        "m_ReferenceResolution": {"x": 1000, "y": 600}}),
            "12": obj("HorizontalLayoutGroup", {"m_GameObject": {"fileID": "1"}, "m_Spacing": 10,
                                                  "m_ChildForceExpandWidth": 0}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output, lambda ref: "tile.png")
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text())["controls"]
            self.assertEqual([v["source"] for v in controls], ["1", "8", "4"])
            self.assertEqual(controls[0]["kind"], "container")
            self.assertEqual(controls[-1]["kind"], "button")
            self.assertEqual(controls[-1]["graphic"]["alpha"], .5)
            css = (output / "unity-canvas-000-1.rcss").read_text()
            self.assertIn("width:10.00000vw", css)
            self.assertIn("margin-left:11.00000vw", css)
            rml = (output / "unity-canvas-000-1.rml").read_text()
            self.assertRegex(rml, '<button id="unity-4"[^>]*><img [^>]*src="tile.png"')

    def test_initial_menu_and_canvas_group_do_not_steal_input(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Bar"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Menu"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("CanvasGroup", {"m_GameObject": {"fileID": "4"}, "m_BlocksRaycasts": "0",
                                       "m_Interactable": "1"}),
            "7": obj("GameObject", {"m_Name": "Choice"}),
            "8": obj("RectTransform", {"m_GameObject": {"fileID": "7"}, "m_Father": {"fileID": "5"}}),
            "9": obj("Button", {"m_GameObject": {"fileID": "7"}}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output, presentation={"canvas": "1", "initiallyHidden": ["4"]})
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text())["controls"]
            self.assertFalse(controls[-1]["initiallyVisible"])
            self.assertFalse(controls[-1]["canvasGroupBlocksRaycasts"])
            rml = (output / "unity-canvas-000-1.rml").read_text()
            self.assertRegex(rml, 'id="unity-4"[^>]*style="display:none"')
            self.assertIn("pointer-events:none", (output / "unity-canvas-000-1.rcss").read_text())

    def test_keyless_actions_and_inactive_menu_use_project_script(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Root"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Help"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Button", {"m_GameObject": {"fileID": "4"}}),
            "7": obj("GameObject", {"m_Name": "HelpMenu", "m_IsActive": "0"}),
            "8": obj("RectTransform", {"m_GameObject": {"fileID": "7"}, "m_Father": {"fileID": "2"}}),
        }
        panel = {"source": "7", "trigger": "4", "title": "Help & FAQ", "items": [
            {"id": "hint", "label": "Toggle", "op": "toggle", "value": "unity-4"}]}
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            mount = compile_canvases(docs, output, presentation={"menus": [panel]})[0]
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertIn('id="unity-7" class="unity-menu" style="display:none"', rml)
            self.assertIn("Help &amp; FAQ", rml)
            project = {"runtime": {"schemaVersion": 1, "input": {"move": [65], "ui.close": [256]}}}
            bind_actions(project, mount)
            actions = project["runtime"]["input"]
            self.assertEqual(actions["ui.click:unity-4"], [])
            self.assertEqual(actions["ui.close"], [256])
            self.assertEqual(actions["move"], [65])
            node = {}
            mount_canvas(node, mount)
            script = node["components"]["azure.script"]
            self.assertEqual(script["version"], 2)
            self.assertTrue((output / Path(script["data"]["librarySet"]).name).is_file())
            self.assertTrue((output / "unity-controls.lua").is_file())
            bind_actions(project, {}, mount["actions"])
            self.assertEqual(actions, {"move": [65], "ui.close": [256]})
            with self.assertRaisesRegex(ValueError, "Unbound UI control"):
                compile_canvases(docs, output, presentation={"menus": [dict(panel, trigger="99")]})

    def test_declarative_hidden_name_filter_omits_runtime_overlay(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "PomodoroPauseSign", "m_IsActive": "1"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Image", {"m_GameObject": {"fileID": "4"}, "m_Color": {"a": 1}}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output, hidden_name_contains=("PomodoroPauseSign",))
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertNotIn("PomodoroPauseSign", rml)

    def test_initial_clock_labels_are_bound_only_on_the_selected_canvas(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
        }
        for node in (4, 7, 10):
            owner = {"fileID": str(node)}
            docs[str(node)] = obj("GameObject", {"m_Name": "Label", "m_IsActive": "1"})
            docs[str(node+1)] = obj("RectTransform", {"m_GameObject": owner, "m_Father": {"fileID": "2"}})
            docs[str(node+2)] = obj("Text", {"m_GameObject": owner, "m_text": "placeholder"})
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            for selected in ("1", "11"):
                options = {"canvas": selected, "clock": {"date": "4", "time": "7"}}
                compile_canvases(docs, output, presentation=options)
                rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf8")
                self.assertEqual(rml.count("data-initial-text="), 2 if selected == "1" else 0)
                for name, field in (("4", "date"), ("7", "time")):
                    if selected == "1":
                        self.assertRegex(rml, f'id="unity-{name}"[^>]*data-initial-text="local-{field}"')

    def test_image_text_and_button_metadata_are_preserved(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Panel", "m_IsActive": "1"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Image", {"m_GameObject": {"fileID": "4"}, "m_Color": {"r": .2, "g": .4, "b": .6, "a": .5},
                                  "m_Type": "1", "m_PreserveAspect": "1", "m_Sprite": {"guid": "a" * 32, "fileID": "21300000"}}),
            "7": obj("GameObject", {"m_Name": "Title", "m_IsActive": "1"}),
            "8": obj("RectTransform", {"m_GameObject": {"fileID": "7"}, "m_Father": {"fileID": "2"}}),
            "9": obj("TextMeshProUGUI", {"m_GameObject": {"fileID": "7"}, "m_text": "Hello", "m_fontSize": "24",
                                            "m_alignment": "4", "m_fontAsset": {"guid": "b" * 32, "fileID": "11400000"}}),
            "10": obj("GameObject", {"m_Name": "DisabledButton", "m_IsActive": "1"}),
            "11": obj("RectTransform", {"m_GameObject": {"fileID": "10"}, "m_Father": {"fileID": "2"}}),
            "12": obj("Button", {"m_GameObject": {"fileID": "10"}, "m_Interactable": "0",
                                    "m_OnClick": {"m_PersistentCalls": {"m_Calls": [{"target": 1}, {"target": 2}]}}}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output)
            controls = json.loads((output / "unity-canvas-000-1.controls.json").read_text(encoding="utf-8"))["controls"]
            image, text_control, button = controls[1:]
            self.assertEqual(image["imageType"], "sliced")
            self.assertAlmostEqual(image["alpha"], .5)
            self.assertTrue(image["preserveAspect"])
            self.assertEqual(text_control["fontSize"], 24)
            self.assertEqual(text_control["alignment"], "center")
            self.assertEqual(text_control["font"]["guid"], "b" * 32)
            self.assertFalse(button["interactable"])
            self.assertEqual(button["eventCount"], 2)
            self.assertEqual(button["action"], "ui.click:unity-10")
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertIn('data-unity-image-type="sliced"', rml)
            self.assertIn('id="unity-10" class="unity-button"', rml)
            self.assertIn('data-action="ui.click:unity-10"', rml)
            self.assertIn(" disabled>", rml)
            css = (output / "unity-canvas-000-1.rcss").read_text(encoding="utf-8")
            self.assertIn("#unity-4{", css)
            self.assertIn("opacity:0.50000", css)
            self.assertIn("#unity-7{", css)
            self.assertIn("font-size:24.000px", css)
            self.assertNotIn("calc(", css)
            self.assertNotIn("object-fit:", css)
            self.assertNotIn("color:inherit", css)
            self.assertIn("background-color:transparent", css)
            for rule in css.splitlines():
                if rule.startswith("#unity-"):
                    self.assertEqual(rule.count("{"), 1)
                    self.assertEqual(rule.count("}"), 1)
                    self.assertTrue(rule.endswith("}"))

    def test_sprite_paths_use_relocatable_document_path(self):
        docs = {
            "1": obj("GameObject", {"m_Name": "Hud", "m_IsActive": "1"}),
            "2": obj("RectTransform", {"m_GameObject": {"fileID": "1"}, "m_Father": {"fileID": "0"}}),
            "3": obj("Canvas", {"m_GameObject": {"fileID": "1"}}),
            "4": obj("GameObject", {"m_Name": "Icon", "m_IsActive": "1"}),
            "5": obj("RectTransform", {"m_GameObject": {"fileID": "4"}, "m_Father": {"fileID": "2"}}),
            "6": obj("Image", {"m_GameObject": {"fileID": "4"},
                                  "m_Sprite": {"guid": "a" * 32, "fileID": "21300000"}}),
        }
        with tempfile.TemporaryDirectory() as directory:
            output = Path(directory)
            compile_canvases(docs, output, lambda reference: "ui-sprite-test.png")
            rml = (output / "unity-canvas-000-1.rml").read_text(encoding="utf-8")
            self.assertIn('src="ui-sprite-test.png"', rml)


if __name__ == "__main__":
    unittest.main()
