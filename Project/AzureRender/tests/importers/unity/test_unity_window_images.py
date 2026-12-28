"""Source material identity, occlusion, and period-dependent sky surfaces."""
from copy import deepcopy
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

from unity_window_images import install_window_images, plan_window_images


class WindowImages(unittest.TestCase):
    @staticmethod
    def resolve(texture):
        return Path(texture["guid"] + ".png")

    @staticmethod
    def read(path):
        return b"\x89PNG\r\n\x1a\n" + path.stem.encode()

    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.model = {"materials": [{"name": "sphere"}, {"name": "edge"}], "meshes": [{"primitives": [
            {"attributes": {"TEXCOORD_0": 4}, "material": i} for i in (0, 1)]}]}
        (self.root / "base.gltf").write_text(json.dumps(self.model))
        self.level = {"resources": [{"id": "base", "asset": "assets:/base.gltf"}],
                      "nodes": [{"id": "original", "parentId": "node-3", "resourceId": "base",
                                 "components": {"azure.renderable": {}}}, {"id": "node-3"}],
                      "lightingVariants": {"entries": [{"lightingScenario": {"preset": k}} for k in ("am", "pm")],
                          "skyViews": {"entries": [{"name": "Sky", "activeNodes": ["original"]}]}}}
        self.view = {"scenery": {}}
        self.materials, self.draws = {}, []
        self.windows = {"Sky": {"renderers": self.draws}}
        self.desktop = {"Sky": {"materials": ["sphere", "edge"], "texture": "_Map", "shader": "Flat"}}
        self.mobile = {"Sky": {"materials": ["disk"], "texture": "_Map", "shader": "Flat",
                               "mask": "_Alpha", "replace": ["sphere", "edge"],
                               "periods": {"am": {"index": 0, "tint": "_A"}, "pm": {"index": 1, "tint": "_B"}}}}
        for name in ("sphere", "edge", "disk"):
            floats = {"_AlphaClip": int(name == "sphere"), "_Surface": int(name != "sphere"),
                      "_DstBlend": int(name == "edge"), "_Cull": 0, "_Cutoff": .3}
            self.materials[name] = {"name": name, "shaderName": "Flat", "properties": {
                "m_Floats": [{k: v} for k, v in floats.items()],
                "m_Colors": [{k: dict(r=v, g=1, b=1, a=1)} for k, v in [("_A", 1), ("_B", 2), ("_BaseColor", 1)]],
                "m_TexEnvs": [{k: {"m_Texture": {"guid": name+k}}} for k in ("_Map", "_Alpha")]}}
        self.draws.extend([{"enabled": True, "type": "MeshRenderer", "transform": str(i),
                            "materials": names, "nodes": []} for i, names in [(3, ["sphere", "edge"]), (7, ["disk"])]])
        self.level["nodes"] += [{"id": "other", "resourceId": "mobile", "parentId": "node-7",
                                  "components": {"azure.renderable": {}}}, {"id": "node-7"}]
        self.level["resources"].append({"id": "mobile", "asset": "assets:/m.gltf"})
        model = deepcopy(self.model)
        model["materials"] = [{"name": "disk"}]
        model["meshes"][0]["primitives"].pop()
        (self.root / "m.gltf").write_text(json.dumps(model))

    def publish(self, rules):
        plans = plan_window_images(self, self.windows, self.materials, rules)
        return install_window_images(self.root, self.level, self.view, plans)

    def read_slot(self, nid):
        row, = (n for n in self.level["nodes"] if n["id"] == nid)
        self.assertFalse(row["components"]["azure.renderable"]["data"]["visible"])
        return json.loads((self.root / (row["resourceId"] + ".gltf")).read_bytes())

    def test_cutout_depth_and_additive_edge_preserve_geometry(self):
        self.assertEqual(self.publish(self.desktop)["nodes"], 1)
        key, = self.level["lightingVariants"]["skyViews"]["entries"][0]["activeNodes"]
        model = self.read_slot(key)
        self.assertEqual(model["meshes"], self.model["meshes"])
        self.assertNotEqual(model["images"][0], model["images"][1])
        disc, light = model["materials"]
        self.assertEqual((disc["alphaMode"], disc["alphaCutoff"]), ("MASK", .3))
        self.assertEqual(light["extras"]["azureRenderMaterial"]["surface"]["composite"], "additive")
        self.assertEqual(light["extras"]["azureRenderMaterial"]["surface"]["depthCompare"], "less-or-equal")

    def test_extra_light_pass_draws_the_final_submesh(self):
        self.model["meshes"][0]["primitives"].pop()
        (self.root / "base.gltf").write_text(json.dumps(self.model))
        self.publish(self.desktop)
        key, = self.level["lightingVariants"]["skyViews"]["entries"][0]["activeNodes"]
        first, second = self.read_slot(key)["meshes"][0]["primitives"]
        self.assertEqual(second, dict(first, material=1))

    def test_mobile_mask_and_hdr_tint_are_exclusive(self):
        self.assertEqual(self.publish(self.mobile), {"nodes": 2, "models": 2, "palettes": 1})
        self.assertFalse(self.level["lightingVariants"]["skyViews"]["entries"][0]["activeNodes"])
        for key, item in self.view["scenery"]["periodSurfaces"]["Sky"].items():
            model = self.read_slot(item["id"])
            p = model["materials"][0]["extras"]["azureRenderMaterial"]["surface"]
            self.assertEqual(p["layers"][1]["sampleMode"], "red-as-alpha")
            self.assertEqual(p["tint"][0], 1 if key == "am" else 2)
            self.assertEqual(p["layers"][1]["texture"], 1)

    def test_cutout_period_gain_keeps_clip_and_linear_hdr(self):
        options = self.mobile["Sky"]
        del options["mask"]
        options["periods"]["pm"]["gain"] = [.5, .75, 2]
        for row in self.materials["disk"]["properties"]["m_Floats"]:
            if "_AlphaClip" in row:
                row["_AlphaClip"] = 1
        self.assertEqual(self.publish(self.mobile), {"nodes": 2, "models": 2, "palettes": 1})
        self.assertFalse(self.level["lightingVariants"]["skyViews"]["entries"][0]["activeNodes"])
        for period, slot in self.view["scenery"]["periodSurfaces"]["Sky"].items():
            model = self.read_slot(slot["id"])
            self.assertEqual(len(model["images"]), 1)
            mat, = model["materials"]
            self.assertEqual((mat["alphaMode"], mat["alphaCutoff"]), ("MASK", .3))
            profile = mat["extras"]["azureRenderMaterial"]
            self.assertEqual(profile["features"], ["unlit-surface"])
            scale = profile.get("radianceScale", 1)
            r, g, b, a = mat["pbrMetallicRoughness"]["baseColorFactor"]
            self.assertLessEqual(max(r, g, b), 1)
            self.assertEqual([r*scale, g*scale, b*scale, a],
                             [1, .75, 2, 1] if period == "pm" else [1]*4)

    def test_malformed_period_does_not_publish(self):
        options = self.mobile["Sky"]
        del options["mask"]
        for gain in ([True, 1, 1], [1], [1, 1, -1], [1, 1, float("nan")], [9, 1, 1]):
            with self.subTest(gain=gain), self.assertRaises(ValueError):
                options["periods"]["pm"]["gain"] = gain
                self.publish(self.mobile)
        self.assertFalse(list(self.root.glob("window-image-*")))

    def test_invalid_slot_and_ambiguous_source_leave_graph_unchanged(self):
        original = deepcopy(self.level)
        self.mobile["Sky"]["periods"]["pm"]["index"] = 0
        with self.assertRaises(ValueError):
            self.publish(self.mobile)
        self.draws.append(self.draws[0])
        with self.assertRaises(ValueError):
            self.publish(self.desktop)
        self.assertEqual(original, self.level)
        self.assertFalse(list(self.root.glob("window-image-*")))

    def test_missing_uv_refuses_substitution(self):
        self.model["meshes"][0]["primitives"][0]["attributes"].clear()
        (self.root / "base.gltf").write_text(json.dumps(self.model))
        with self.assertRaisesRegex(ValueError, "UV0"):
            self.publish(self.desktop)
