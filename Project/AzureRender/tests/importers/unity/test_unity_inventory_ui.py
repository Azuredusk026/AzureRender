from pathlib import Path
from types import SimpleNamespace
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_inventory_ui import catalog_icons, environment_menu
from unity_ui_text import LocalizedText
from unity_widgets import MenuWriter


def ref(i):
    return {"fileID":str(i)}


class InventoryUiTests(unittest.TestCase):
    def test_selector_reference_disambiguates_auto_and_readable_controls(self):
        source = {"board": {"periodSunTarget": ref(100)},
                  "50": {"location":"4", "interact":ref(23)},
                  "100": {"location":"4", "interact":ref(24)},
                  "101": {"location":"12", "interact":ref(25)}}
        for key in (23,24,25):
            source[str(key)]={"on":[ref(0),ref(key+100)]}
            source[str(key+100)]={"m_Sprite":ref(key+400)}
        canvas = SimpleNamespace(documents={k: SimpleNamespace(data=v) for k,v in source.items()},
                                 resolver=lambda s:s["fileID"]+".png")
        items = [{"key":"Night","id":12},{"key":"Sun","id":4}]
        spec = {"index":"location","selector":"interact","images":"on","controller":["period","Target"]}
        icons = catalog_icons(canvas, items, spec)
        self.assertEqual(icons,{"Sun":"assets:/424.png","Night":"assets:/425.png"})
        del canvas.documents["board"]
        with self.assertRaisesRegex(ValueError,"Ambiguous"):
            catalog_icons(canvas, items, spec)
        del canvas.documents["50"]
        del canvas.documents["125"]
        with self.assertRaisesRegex(ValueError,"Missing"):
            catalog_icons(canvas, items, spec)

    def test_loop_menu_preserves_lighting_actions_and_paginates_by_source(self):
        options={"residentLighting":["day","late"], "inventory":{"windows":"Views","sound":"Ambient"}}
        canvas=SimpleNamespace(options=options,css=[],controls=[],text=LocalizedText({}))
        view={"inventory":{"environments":{"Day":"assets:/sun.png","Late":"assets:/night.png",
                                         "Fall":"assets:/leaf.png"}}}
        entry={"id":"unity-room","items":[]}
        markup=environment_menu(MenuWriter(canvas,set(),entry),view,"Room")
        self.assertEqual([x["value"] for x in entry["items"] if x["op"]=="lighting"], ["day","late"])
        self.assertEqual(len([x for x in entry["items"] if x["op"]=="select"]),12)
        self.assertIn('id="unity-room-choice-1-icon"',markup)
        self.assertIn('data-action="ui.click:unity-room-up"',markup)
        self.assertIn('src="sun.png"',markup)
        self.assertEqual(len(set(v["id"] for v in canvas.controls)),len(canvas.controls))

    def test_equipment_thumbnails_prefer_skin_and_fall_back_to_source_model(self):
        from unity_inventory_ui import equipment_icons
        src = {"models": [{"id": 7, "key": "coat"}], "skins": [
            {"key": "black", "model": 7, "thumbnail": "", "fileID": "0"},
            {"key": "red", "model": 7, "thumbnail": "rgb", "fileID": "9"}]}
        icons = equipment_icons(src, {"coat": "assets:/base.png"},
                                lambda ref: ref["guid"] + ref["fileID"] + ".png")
        self.assertEqual(icons, {"black": "assets:/base.png", "red": "assets:/rgb9.png"})
        with self.assertRaisesRegex(ValueError, "thumbnail"):
            equipment_icons(src, {"coat": "assets:/base.png"}, lambda ref: None)
