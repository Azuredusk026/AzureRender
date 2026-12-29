"""Exercise the split publication path with a portable scene, without a style profile."""
from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from test_unity_import import HERE, augment_package, compile_project, read


class SourcePublication(unittest.TestCase):
    def test_assembly_preserves_mesh_content_and_reuses_the_same_input_snapshot(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = HERE / "fixture"
            package = root / "compiled"
            config = root / "runtime.json"
            config.write_text(json.dumps({"schemaVersion": 1, "refreshBoundMaterials": True}))
            scene = "Assets/Gallery.unity"
            report = compile_project(source, scene, package, runtime_config=config, preserve_unity_properties=True)
            files = {package / "assets" / row["mesh"] for row in report["bindings"]}
            before = {p: read(p).get("buffers") for p in files}
            assembled = augment_package(package, source, scene, config, materials_only=True)
            self.assertEqual(assembled["sourceMaterials"]["models"], len(files))
            self.assertNotIn("materialProfiles", assembled)
            from augment_package import finish_inventory
            pending = augment_package(package, source, scene, config, defer_inventory=True)
            self.assertTrue(pending["inventoryPending"])
            self.assertNotIn("outputs", pending)
            published = finish_inventory(package)
            self.assertNotIn("inventoryPending", published)
            with self.assertRaisesRegex(ValueError, "staged"):
                finish_inventory(package)
            self.assertEqual(published["sourceMaterials"], assembled["sourceMaterials"])
            self.assertTrue(published["materials"])
            for path in files:
                self.assertEqual(read(path).get("buffers"), before[path])
                self.assertEqual(published["outputs"]["assets/" + path.name], sha256(path.read_bytes()).hexdigest())
            with self.assertRaisesRegex(ValueError, "Material-only"):
                augment_package(package, source, scene, config, materials_only=True, prepare_only=True)


class RefreshProbeAnchorTests(unittest.TestCase):
    def setUp(self):
        from types import SimpleNamespace as Obj
        from unity_mesh import Model

        def transform(owner):
            return Obj(data={"m_GameObject": {"fileID": owner}, "m_LocalPosition": dict(x=0, y=0, z=0),
                             "m_LocalRotation": dict(x=0, y=0, z=0, w=1), "m_LocalScale": dict(x=1, y=1, z=1)})

        self.renderer = Obj(data={"m_ProbeAnchor": {"fileID": "3"}, "m_LightProbeUsage": 1,
                                  "m_Materials": [{"guid": "test", "fileID": "88"}]})
        self.compiler = Obj(transforms={k: transform(k) for k in "123"},
                            objects={"1": Obj(data={"m_Name": "rig"}), "2": Obj(data={"m_Name": "part"}),
                                     "3": Obj(data={"m_Name": "part"})},
                            children={"1": ["2", "3"], "2": [], "3": []},
                            components={"2": {"SkinnedMeshRenderer": [self.renderer]}})
        self.template = Model()
        self.template.data["materials"] = [{"extras": {"azureRenderMaterial": {
            "schemaVersion": 2, "class": "generic", "stylizedToon": {"schemaVersion": 1}}}}]
        self.model = {"nodes": [{"name": "rig", "children": [1, 2]}, {"name": "part", "mesh": 0},
                                {"name": "part"}], "meshes": [{"primitives": [{"material": 0}]}],
                      "materials": [{"extras": {"azureSlotId": "unity-slot-0"}}]}

    def refresh(self):
        from unity_surface_refresh import _rebind
        bindings = [{"node": "mesh-1", "transform": "2", "meshNode": 1}]
        _rebind(self.compiler, self.model, bindings, {("test", "88"): (self.template, "slot")}, set())
        return self.model["materials"][0]["extras"].get("azureProbeAnchor")

    def test_rebind_uses_transform_identity_and_leaves_shared_templates_portable(self):
        self.assertEqual(self.refresh(), 2)
        self.assertNotIn("azureProbeAnchor", self.template.data["materials"][0]["extras"])
        self.renderer.data["m_ProbeAnchor"] = {"fileID": "1"}
        self.assertEqual(self.refresh(), 0)
        self.renderer.data["m_LightProbeUsage"] = 0
        self.assertIsNone(self.refresh())

    def test_refresh_rejects_a_changed_joint_hierarchy(self):
        self.model["nodes"][0]["children"] = [2, 1]
        with self.assertRaisesRegex(ValueError, "hierarchy"):
            self.refresh()
