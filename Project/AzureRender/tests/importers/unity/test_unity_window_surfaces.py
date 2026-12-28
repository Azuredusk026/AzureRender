"""Exercise source-driven transparent windows without a recovered scene."""
from copy import deepcopy
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class WindowSurfaces(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory()
        self.addCleanup(self.scratch.cleanup)
        self.assets = Path(self.scratch.name)
        self.settings = {"flow": {"shader": "Test/Glass", "opacity": .6, "secondaryStrength": .75},
                         "band": {"shader": "Test/Light", "phaseSpeeds": [2.1, 1.7, 1.3]}}
        self.glass = {"shaderName": "Test/Glass", "properties": {
            "m_Floats": [{"_DropSpeed": ".17"}, {"_SuputterSpeed": "5"}, {"_Recoil": "0.02"}],
            "m_Colors": [{"_Tiling": dict(r=5, g=3, b=0, a=0)}],
            "m_TexEnvs": [{k: {"m_Texture": {"guid": k}}} for k in ("_Drop", "_Suputter")]}}
        self.band = {"shaderName": "Test/Light", "name": "ribbon", "properties": {
            "m_Floats": [{k: v} for k, v in {"_TimeScale": .2, "_BottomScale": -5, "_TopScale": 7,
                         "_CellDensity": .6, "_NoiseScale": 1.9, "_Center": -2, "_Scale": .46,
                         "_Contrast": .3}.items()],
            "m_Colors": [{"_TopColor": dict(r=1, g=2, b=.5, a=0)}, {"_BottomColor": dict(r=1, g=0, b=.2, a=1)}]}}
        self.materials = {"a": self.glass, "b": self.band}
        pane = {"type": "MeshRenderer", "enabled": True, "materials": ["a"], "nodes": [],
                "transform": "42", "mesh": {"fileID": "10210", "guid": "0000000000000000e000000000000000"}}
        glow = dict(pane, materials=["b"], nodes=["mesh-4"], transform="4", mesh={"fileID": "7"})
        self.windows = {"Mist": {"renderers": [pane, dict(pane, transform="23")]},
                        "Sky": {"renderers": [glow]}}
        self.level = {"lightingVariants": {"skyViews": {"entries": [
            {"name": "Mist", "sky": {}, "activeNodes": []},
            {"name": "Sky", "sky": {"aurora": .8}, "activeNodes": ["moon"]}]}},
            "nodes": [{"id": "node-" + t, "components": {"azure.transform": {}}} for t in ("42","23","4")],
            "resources": [{"id": "mesh-4", "asset": "assets:/glow.gltf"}]}
        self.level["nodes"].append({"id": "mesh-4", "resourceId": "mesh-4", "parentId": "node-4",
            "materialSlots": {"slot": "old"}, "components": {"azure.renderable": {"data": {"visible": False}}}})
        self.model = {"materials": [{"name": "ribbon"}], "meshes": [{"primitives": [
            {"material": 0, "attributes": {"POSITION": 0, "COLOR_0": 1}}]}]}
        (self.assets / "glow.gltf").write_text(json.dumps(self.model))

    def read(self, path):
        return b"\x89PNG\r\n\x1a\n" + path.name.encode()

    def resolve(self, ref):
        return self.assets / (ref["guid"] + ".png")

    def prepare(self):
        from unity_window_surfaces import plan_surfaces
        return plan_surfaces(self, self.windows, self.materials, self.settings)

    def test_only_requested_shader_families_are_imported(self):
        self.settings = {}
        self.assertEqual(self.prepare(), [])
        self.settings = {"band": {"shader": "Other", "phaseSpeeds": [1, 2, 3]}}
        with self.assertRaises(ValueError):
            self.prepare()

    def test_six_fields_and_two_independent_windows(self):
        from unity_window_surfaces import install_surfaces
        result = install_surfaces(self.assets, self.level, self.prepare())
        self.assertEqual(result["flow"], 2)
        self.assertEqual(result["band"], 1)
        rain, sky = self.level["lightingVariants"]["skyViews"]["entries"]
        self.assertEqual(len(rain["activeNodes"]), 2)
        self.assertEqual(sky["sky"]["aurora"], 0)
        self.assertEqual(sky["activeNodes"][0], "moon")
        resources = {r["id"]: r["asset"][8:] for r in self.level["resources"]}
        def model(leaf):
            node = next(n for n in self.level["nodes"] if n["id"] == leaf)
            self.assertNotIn("materialSlots", node)
            return json.loads((self.assets / resources[node["resourceId"]]).read_bytes())
        flow = model(rain["activeNodes"][1])
        self.assertEqual(len(flow["images"]), 2)
        self.assertEqual(flow, model(rain["activeNodes"][0]))
        refraction = flow["materials"][0]["extras"]["azureRenderMaterial"]["sceneRefraction"]
        self.assertEqual(refraction["uvTransform"], [5, 3, 0, 0])
        self.assertEqual(refraction["flow"]["primaryVelocity"], [0, .17])
        self.assertEqual(refraction["flow"]["secondaryVelocity"], [0, 5])
        self.assertNotIn("oscillation", refraction["flow"])
        band = model(sky["activeNodes"][1])
        self.assertEqual(band["meshes"], self.model["meshes"])
        surface = band["materials"][0]["extras"]["azureRenderMaterial"]["surface"]
        self.assertEqual(surface["clock"]["rate"], .2)
        self.assertEqual(surface["layers"][0]["upperColor"], [1, 2, .5])
        self.assertEqual(surface["layers"][0]["peak"], .25)
        self.assertEqual(self.model, json.loads((self.assets / "glow.gltf").read_bytes()))

    def test_optional_wave_reads_signed_offset_and_angular_speed(self):
        rule = self.settings["flow"]
        rule["oscillationAxis"] = "u"
        with self.assertRaisesRegex(ValueError, "_FlapSpeed"):
            self.prepare()
        self.glass["properties"]["m_Floats"].extend([{"_FlapOffset": -.2}, {"_FlapSpeed": "6"}])
        for axis, expected in (("u", [-.2, 0, 6]), ("v", [0, -.2, 6])):
            rule["oscillationAxis"] = axis
            plan = next(p for p in self.prepare() if p["kind"] == "flow")
            profile = plan["value"]["materials"][0]["extras"]["azureRenderMaterial"]
            self.assertEqual(profile["sceneRefraction"]["flow"]["oscillation"], expected)
        rule["oscillationAxis"] = "w"
        with self.assertRaisesRegex(ValueError, "Invalid surface rule"):
            self.prepare()

    def bound_quad(self):
        pane = self.windows["Mist"]["renderers"][0]
        pane["nodes"] = ["old-pane"]
        self.level["nodes"].append({"id": "old-pane", "parentId": "node-42", "resourceId": "quad",
            "components": {"azure.renderable": {"data": {"visible": False}}}})
        self.level["resources"].append({"id": "quad", "asset": "assets:/quad.gltf"})
        return self.prepare()

    def test_bound_quad_survives_in_source_only(self):
        from unity_window_surfaces import install_surfaces
        from unity_ui_lighting import _compact_static
        plans = self.bound_quad()
        bakes = [deepcopy(self.level) for _ in range(4)]
        source = deepcopy(bakes)
        install_surfaces(self.assets, self.level, plans, bakes=bakes, view={})
        _compact_static(self.level, {})
        self.assertEqual(bakes, source)
        ids = {n["id"]: n for n in self.level["nodes"]}
        self.assertNotIn("old-pane", ids)
        self.assertEqual(ids["window-flow-node-42"]["parentId"], "node-42")
        self.assertIn("window-flow-node-42", self.level["lightingVariants"]["skyViews"]["entries"][0]["activeNodes"])

    def test_bound_quad_rejects_ownership_and_hierarchy_conflicts_before_writing(self):
        from unity_window_surfaces import install_surfaces
        plans = self.bound_quad()
        before = deepcopy(self.level)
        for case in ("visible", "bake", "sky", "script", "child", "moved", "missing", "canvas"):
            with self.subTest(case=case):
                bakes = [deepcopy(before) for _ in range(4)]
                other = bakes[-1]
                node = other["nodes"][-1]
                view = {}
                if case == "visible":
                    node["components"]["azure.renderable"]["data"]["visible"] = True
                elif case == "bake":
                    other["lightingVariants"]["entries"] = [{"activeNodes": ["old-pane"]}]
                elif case == "sky":
                    other["lightingVariants"]["skyViews"]["entries"][1]["activeNodes"].append("old-pane")
                elif case == "script":
                    node["components"]["azure.script"] = {}
                elif case == "child":
                    other["nodes"].append({"id": "child", "parentId": "old-pane"})
                elif case == "moved":
                    node["parentId"] = "node-23"
                elif case == "missing":
                    other["nodes"].pop()
                else:
                    view["binding"] = "old-pane"
                with self.assertRaises(ValueError):
                    install_surfaces(self.assets, self.level, plans, bakes=bakes, view=view)
                self.assertEqual(before, self.level)
                self.assertFalse(list(self.assets.glob("window-*.gltf")))

    def test_local_planes_follow_ancestors_without_mutating_the_material(self):
        from unity_window_surfaces import install_surfaces
        self.settings["band"]["heightSpace"] = "local"
        plans = self.prepare()
        parent = next(n for n in self.level["nodes"] if n["id"] == "node-4")
        parent["components"]["azure.transform"] = {"data": {
            "translation": [9, 32, 2], "rotation": [0, 27, 0], "scale": [1, 5, 2]}}
        parent["parentId"] = "root"
        self.level["nodes"].append({"id": "root", "components": {
            "azure.transform": {"data": {"translation": [0, 3, 0], "scale": [1, 2, 1]}}}})
        install_surfaces(self.assets, self.level, plans)
        key = next(n["resourceId"] for n in self.level["nodes"] if n["id"] == "window-band-node-4")
        output = json.loads((self.assets / (key + ".gltf")).read_bytes())
        def layer(material):
            return material["extras"]["azureRenderMaterial"]["surface"]["layers"][0]
        original = layer(next(plan["value"] for plan in plans if plan["kind"] == "band"))
        transformed = layer(output["materials"][0])
        self.assertEqual(original["heights"], [-5, 7])
        self.assertEqual(transformed["heights"], [17, 137])
        self.assertEqual(dict(original, heights=[17, 137]), transformed)

    def test_bounds_fit_keeps_normalized_peak_and_uses_parent(self):
        from unity_window_surfaces import install_surfaces
        self.settings["band"]["heightSpace"] = "bounds"
        parent = next(n for n in self.level["nodes"] if n["id"] == "node-4")
        parent["components"]["azure.transform"] = {"data": {
            "translation": [0, 32, 0], "scale": [1, 5, 1]}}
        pos = {"type": "VEC3", "min": [0, -2, 0], "max": [1, -2, 1]}
        self.model.update(nodes=[{"mesh": 0}], accessors=[pos])
        path = self.assets / "glow.gltf"
        path.write_text(json.dumps(self.model))
        with self.assertRaisesRegex(ValueError, "Empty band"):
            install_surfaces(self.assets, self.level, self.prepare())
        pos["max"][1] = 3
        path.write_text(json.dumps(self.model))
        install_surfaces(self.assets, self.level, self.prepare())
        output = json.loads(next(self.assets.glob("window-band-*.gltf")).read_bytes())
        layer = output["materials"][0]["extras"]["azureRenderMaterial"]["surface"]["layers"][0]
        self.assertEqual(layer["heights"], [22, 47])
        self.assertEqual(layer["peak"], .25)

    def test_local_planes_reject_cycles_and_tilt(self):
        from unity_window_surfaces import install_surfaces
        self.settings["band"]["heightSpace"] = "local"
        parent = next(n for n in self.level["nodes"] if n["id"] == "node-4")
        parent["parentId"] = "node-4"
        with self.assertRaisesRegex(ValueError, "hierarchy"):
            install_surfaces(self.assets, self.level, self.prepare())
        parent.pop("parentId")
        parent["components"]["azure.transform"] = {"data": {"rotation": [12, 0, 0]}}
        with self.assertRaisesRegex(ValueError, "horizontal"):
            install_surfaces(self.assets, self.level, self.prepare())

    def test_invalid_source_and_partial_binding_roll_back(self):
        from unity_window_surfaces import install_surfaces
        for bad in ("nan", 65):
            broken = deepcopy(self.glass)
            broken["properties"]["m_Floats"][0]["_DropSpeed"] = bad
            self.materials["a"] = broken
            with self.assertRaises(ValueError):
                self.prepare()
        self.materials["a"] = self.glass
        self.level["nodes"].pop()
        before = deepcopy(self.level)
        with self.assertRaises(ValueError):
            install_surfaces(self.assets, self.level, self.prepare())
        self.assertEqual(before, self.level)
        self.assertEqual(list(self.assets.glob("*.gltf")), [self.assets / "glow.gltf"])


if __name__ == "__main__":
    unittest.main()
