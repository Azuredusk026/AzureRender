"""Window materials are selected by shader. All numeric properties come from the serialized asset."""
from copy import deepcopy
from hashlib import sha256
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class SourceWindows(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.output = Path(tmp.name)
        self.project = self
        quad = {"type": "MeshRenderer", "enabled": True, "mesh":
                {"guid": "0000000000000000e000000000000000", "fileID": "10210"}, "nodes": []}
        glass = {"shaderName": "Studio/Flow", "properties": {
            "m_Floats": [{"_DropSpeed": "0.2"}, {"_SuputterSpeed": "7.1"}, {"_Recoil": "0.01"}],
            "m_Colors": [{"_Tiling": dict(r=2, g=3, b=0, a=0)}, {"_BaseColor": dict(a=1)}],
            "m_TexEnvs": [{k: {"m_Texture": {"guid": k}}} for k in ("_Drop", "_Suputter")]}}
        other = deepcopy(glass)
        other["properties"]["m_Floats"] += [{"_Opacity": ".35"}, {"_SuputterStrength": ".49"}]
        band = {"name": "curtain", "shaderName": "Studio/Band", "properties": {
            "m_Floats": [{k: v} for k, v in {"_TimeScale": .16, "_BottomScale": -1, "_TopScale": 1,
                         "_CellDensity": .8, "_NoiseScale": 1, "_Center": 0, "_Scale": .7, "_Contrast": .3}.items()],
            "m_Colors": [{"_BottomColor": dict(r=0, g=1, b=1)}, {"_TopColor": dict(r=1, g=7, b=0)}]}}
        windows = {"Mist": {"renderers": [dict(quad, materials=["x"], transform="5"),
                                          dict(quad, materials=["y"], transform="4")]},
                   "Rays": {"renderers": [dict(quad, materials=["z"], transform="3", nodes=["mesh-3"])]}}
        self.doc = {"windows": windows, "materials": {"x": glass, "y": other, "z": band}}
        self.rules = {"flow": {"shader": "Studio/Flow"}, "band": {"shader": "Studio/Band"}}

    def read(self, path):
        return b"\x89PNG\r\n\x1a\n" + path.name.encode()

    def resolve(self, ref):
        return self.output / (ref["guid"] + ".png")

    def compile(self, expected=None):
        from unity_source_windows import bind_source_surfaces
        data = json.dumps(self.doc).encode()
        (self.output / "window-sources.json").write_bytes(data)
        options = {"scenery": {"sourceSurfaces": self.rules}}
        record = {"sha256": expected or sha256(data).hexdigest()}
        bind_source_surfaces(self, options, record)
        return {row["parent"]: row["value"] for row in options["windowSurfaces"]}, record["sourceSurfaces"]

    def test_alpha_and_layer_controls_are_per_material(self):
        meshes, report = self.compile()
        first, second = (meshes[k]["materials"][0] for k in ("node-5", "node-4"))
        refraction = first["extras"]["azureRenderMaterial"]["sceneRefraction"]
        self.assertEqual(first["pbrMetallicRoughness"]["baseColorFactor"][3], refraction["contribution"])
        self.assertEqual(refraction["flow"]["secondaryStrength"], 1)
        self.assertEqual(second["pbrMetallicRoughness"]["baseColorFactor"][3], .35)
        self.assertEqual(second["extras"]["azureRenderMaterial"]["sceneRefraction"]["flow"]["secondaryStrength"], .49)
        self.assertEqual(report["x"]["alpha"], 1)
        self.assertEqual(report["y"]["alpha"], .35)

    def test_band_clock_uses_authored_speed_once_and_retains_hdr(self):
        meshes, _ = self.compile()
        band = meshes["node-3"]["extras"]["azureRenderMaterial"]["surface"]
        self.assertEqual(band["clock"]["rate"], .16)
        self.assertEqual(band["layers"][0]["phaseSpeeds"], [1, 1, 1])
        self.assertEqual(band["layers"][0]["upperColor"], [1, 7, 0])
        self.doc["materials"]["z"]["properties"]["m_Colors"].append({"_PhaseSpeeds": dict(r=1, g=3, b=-1)})
        self.assertEqual(self.compile()[0]["node-3"]["extras"]["azureRenderMaterial"]["surface"]
                         ["layers"][0]["phaseSpeeds"], [1, 3, -1])

    def test_null_slots_have_no_material_and_dangling_keys_fail(self):
        empty = dict(self.doc["windows"]["Mist"]["renderers"][0], transform="8", materials=[None])
        self.doc["windows"]["Mist"]["renderers"].append(empty)
        self.assertNotIn("node-8", self.compile()[0])
        empty["materials"] = ["missing"]
        with self.assertRaisesRegex(ValueError, "Missing window material"):
            self.compile()

    def test_rejects_stale_inventory_or_numeric_profiles(self):
        with self.assertRaisesRegex(ValueError, "inventory"):
            self.compile("changed")
        self.rules["flow"]["opacity"] = .33
        with self.assertRaisesRegex(ValueError, "route"):
            self.compile()


class SourceWindowImageTests(unittest.TestCase):
    def setUp(self):
        from types import SimpleNamespace as Obj
        self.folder = tempfile.TemporaryDirectory()
        self.addCleanup(self.folder.cleanup)
        self.output = Path(self.folder.name)
        self.transforms = {"1": Obj(data=dict(m_LocalPosition=dict(x=5, y=0, z=1))),
                           "2": Obj(data=dict(m_Father=dict(fileID="1"), m_LocalPosition=dict(x=1, y=0, z=1))),
                           "3": Obj(data=dict(m_LocalPosition=dict(x=6.000001, y=0, z=2)))}
        mesh = {"fileID": "12", "guid": "a" * 32}
        draw = dict(name="Disc", type="MeshRenderer", enabled=True, materials=["1:4"], mesh=mesh)
        self.source = dict(draw, renderer="71", transform="2", nodes=["seasonal"])
        self.copy = dict(draw, renderer="72", transform="3", nodes=["season"])
        self.options = {"scenery": {}, "windowImages": [
            {"view": "Lantern", "parent": "node-2", "bindings": ["seasonal"]}]}
        self.visibility = {"season": True, "shelf": False}
        self.lighting = Obj(audit={"scenarios": {"spring": {"visibility": self.visibility}}})
        self.level = {"lightingScenario": {"preset": "spring"}, "nodes": [
            {"id": "season", "components": {"azure.renderable": {"data": {"visible": True}}}},
            {"id": "shelf", "components": {"azure.renderable": {"data": {"visible": True}}}}]}

    def compile(self):
        from unity_source_windows import bind_source_surfaces
        windows = {"Spring": {"renderers": [self.copy]}, "Lantern": {"renderers": [self.source]}}
        data = json.dumps({"windows": windows, "materials": {}}).encode()
        (self.output / "window-sources.json").write_bytes(data)
        report = {"sha256": sha256(data).hexdigest()}
        bind_source_surfaces(self, self.options, report, lighting=self.lighting, levels=[self.level])
        return report.get("imageOwners", [])

    def test_timed_background_defers_to_identical_selectable_image(self):
        record, = self.compile()
        self.assertEqual(record["owner"], "Lantern")
        self.assertEqual(record["period"], "spring")
        self.assertEqual((record["renderer"], record["alias"]), ("71", "72"))
        self.assertEqual(self.visibility, {"season": False, "shelf": False})
        self.assertEqual([n["components"]["azure.renderable"]["data"]["visible"]
                          for n in self.level["nodes"]], [False, True])
        self.assertEqual(self.options["windowImages"][0]["bindings"], ["seasonal"])

    def test_ambiguous_ownership_is_not_inferred(self):
        self.options["windowImages"] *= 2
        self.assertEqual(self.compile(), [])
        self.assertTrue(self.visibility["season"])

    def test_preserve_distinct_instances_or_materials(self):
        base = self.copy
        for values in (dict(mesh={"fileID": "13", "guid": "a" * 32}), dict(materials=["1:6"]),
                       dict(enabled=False), dict(type="SkinnedMeshRenderer"), dict(name="Ring")):
            self.copy = dict(base, **values)
            self.assertFalse(self.compile())
        self.copy = base
        self.transforms["3"].data["m_LocalPosition"]["x"] = 6.1
        self.assertFalse(self.compile())
        self.assertTrue(self.visibility["season"])
