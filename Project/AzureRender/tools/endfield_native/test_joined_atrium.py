import copy
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from prepare_atrium_controls import apply_logistics_phase, prepare
from verify_atrium_controls import verify


class LogisticsPhaseTests(unittest.TestCase):
    def setUp(self):
        self.animator = {"asset": "dynamics:/down_b_s04.json", "state": "flow", "crossfade": 0, "locomotion": False}
        self.scene = {"nodes": [{"id": "moving-logistics-down_b_s04", "resourceId": "moving-logistics-down_b_s04",
                                 "components": {"azure.animator": {"data": self.animator}}}],
                      "resources": [{"id": "moving-logistics-down_b_s04", "asset": "dynamics:/down_b_s04.glb"}]}
        from fit_captured_emitter_phase import make_patch
        self.patch = make_patch(copy.deepcopy(self.scene), {"file": "down_b_s04.glb"}, "moving-logistics-down_b_s04", 0.8172543933990468)

    def test_qualified_phase(self):
        apply_logistics_phase(self.scene, self.patch)
        self.assertEqual(self.animator["startTime"], self.patch[-1]["value"])

    def test_changed_precondition_does_not_modify_scene(self):
        self.animator["state"] = "new"
        original = copy.deepcopy(self.scene)
        with self.assertRaises(ValueError):
            apply_logistics_phase(self.scene, self.patch)
        self.assertEqual(self.scene, original)


class ClothDepthAssemblyTests(unittest.TestCase):
    def make_project(self, directory, binding):
        directory = Path(directory)
        self.material = directory / "assets/linear-display-materials/material-3.azurematerial"
        self.material.parent.mkdir(parents=True)
        self.profile = {"schemaVersion": 2, "class": "fabric"}
        self.material.write_text(json.dumps({"schemaVersion": 3, "typeId": "azure.profile", "surface": {
            "materials": [{"name": "M_actor_laevat_cloth_03", "alphaMode": "BLEND",
                           "extras": {"azureRenderMaterial": self.profile}}]}}), encoding="utf-8")
        self.material.with_suffix(".azurematerial.azmeta").write_text(json.dumps({
            "schemaVersion": 1, "id": "17024246-ec8a-5c32-b68c-b6f1f9d8ff10"}), encoding="utf-8")
        level = directory / "scene/playable.azurelevel"
        level.parent.mkdir()
        level.write_text(json.dumps({"nodes": [
            {"id": "hero", "materialSlots": {"name:M_actor_laevat_cloth_03": binding}},
            {"id": "camera", "components": {"azure.camera": {"data": {"enabled": True}},
                                           "azure.third-person-camera": {"data": {"target": "hero"}}}},
        ]}), encoding="utf-8")
        level.with_suffix(".azurelevel.azmeta").write_text("{}", encoding="utf-8")
        source = directory / "playable.azureproject"
        source.write_text(json.dumps({"mounts": [{"name": "candidate", "path": "assets"},
                                                 {"name": "stage", "path": "scene"}],
                                      "startupScene": "stage:/playable.azurelevel"}), encoding="utf-8")
        return source

    def test_production_assembly_applies_depth_to_bound_fabric(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            original = self.material.read_bytes()
            prepare(source, root / "output", cloth_depth=True)
            target = root / "output" / self.material.relative_to(source.parent)
            self.assertTrue(target.read_bytes().endswith(os.linesep.encode()))
            material = json.loads(target.read_bytes())["surface"]["materials"][0]
            self.assertEqual(material["extras"]["azureRenderMaterial"], {
                **self.profile, "blendDepth": {"schemaVersion": 1, "write": True, "compare": "less-or-equal"}})
            self.assertEqual(self.material.read_bytes(), original)

    def test_production_assembly_rejects_changed_slot_binding(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "different-material")
            with self.assertRaisesRegex(ValueError, "服饰三材质绑定"):
                prepare(source, root / "output", cloth_depth=True)
            self.assertFalse((root / "output").exists())

    def test_material_source_installs_documents_without_rewriting_slots(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            material_id = "17024246-ec8a-5c32-b68c-b6f1f9d8ff10"
            source = self.make_project(root / "input", material_id)
            original = self.material.read_bytes()
            authored = root / "materials/candidate/linear-display-materials/material-3.azurematerial"
            authored.parent.mkdir(parents=True)
            authored.write_bytes(original + b"\n")
            metadata = self.material.with_suffix(".azurematerial.azmeta").read_bytes()
            authored.with_suffix(".azurematerial.azmeta").write_bytes(metadata)

            prepare(source, root / "output", material_source=root / "materials")

            target = root / "output" / self.material.relative_to(source.parent)
            self.assertEqual(target.read_bytes(), authored.read_bytes())
            self.assertEqual(target.with_suffix(".azurematerial.azmeta").read_bytes(), metadata)
            scene = json.loads((root / "output/scene/playable.azurelevel").read_bytes())
            self.assertEqual(scene["nodes"][0]["materialSlots"], {"name:M_actor_laevat_cloth_03": material_id})
            self.assertEqual(self.material.read_bytes(), original)

    def test_material_source_missing_sidecar_does_not_publish(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            authored = root / "materials/candidate/linear-display-materials/material-3.azurematerial"
            authored.parent.mkdir(parents=True)
            authored.write_bytes(self.material.read_bytes())

            with self.assertRaisesRegex(ValueError, "Missing material sidecar"):
                prepare(source, root / "output", material_source=root / "materials")
            self.assertFalse((root / "output").exists())

    def test_private_asset_sources_publish_complete_pairs(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            relative = Path("linear-display-materials/textures/mask.dds")
            private_asset = root / "private/candidate" / relative
            private_asset.parent.mkdir(parents=True)
            private_asset.write_bytes(b"DDS fixture payload")
            private_asset.with_suffix(".dds.azmeta").write_bytes(b'{"schemaVersion": 1}')

            project = prepare(source, root / "output", asset_source=root / "private")

            staged = project.parent / "assets" / relative
            self.assertEqual(staged.read_bytes(), private_asset.read_bytes())
            self.assertEqual(staged.with_suffix(".dds.azmeta").read_bytes(), b'{"schemaVersion": 1}')
            self.assertFalse((source.parent / "assets" / relative).exists())

    def test_missing_private_asset_sidecar_does_not_publish(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            private_asset = root / "private/candidate/mask.dds"
            private_asset.parent.mkdir(parents=True)
            private_asset.write_bytes(b"DDS fixture payload")

            with self.assertRaisesRegex(ValueError, "Missing asset sidecar"):
                prepare(source, root / "output", asset_source=root / "private")
            self.assertFalse((root / "output").exists())

    def test_production_assembly_recovers_from_transient_publication_lock(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            rename = Path.rename
            locked = True

            def rename_once_locked(path, destination):
                nonlocal locked
                if locked:
                    locked = False
                    error = PermissionError("directory is being scanned")
                    error.winerror = 5
                    raise error
                return rename(path, destination)

            with patch.object(Path, "rename", rename_once_locked):
                published = prepare(source, root / "output", cloth_depth=True)
            self.assertTrue(published.is_file())


class BodyBaseColorAssemblyTests(unittest.TestCase):
    def setUp(self):
        self.material = {"name": "M_actor_laevat_body_01",
                         "pbrMetallicRoughness": {"baseColorFactor": [.98, .93, .89, 1],
                                                  "baseColorTexture": {"index": 0}},
                         "extras": {"azureRenderMaterial": {"class": "skin"},
                                    "nativeCharacterProfileSource": {"colors": {"_BaseColor": [1, 1, 1, 1]}}}}
        self.document = {"schemaVersion": 3, "typeId": "azure.profile",
                         "surface": {"materials": [self.material]}}
        self.metadata = {"schemaVersion": 1, "id": "89d76420-10fe-5b1a-80a3-0880ad842506"}

    def test_body_uses_provenance_color_and_preserves_other_material_fields(self):
        from prepare_atrium_controls import apply_body_base_color

        expected = copy.deepcopy(self.document)
        expected["surface"]["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"] = [1, 1, 1, 1]
        apply_body_base_color(self.document, self.metadata)
        self.assertEqual(self.document, expected)

    def test_body_rejects_unqualified_source_color_without_mutating_document(self):
        from prepare_atrium_controls import apply_body_base_color

        self.material["extras"]["nativeCharacterProfileSource"]["colors"]["_BaseColor"] = [.5, .5, .5, 1]
        original = copy.deepcopy(self.document)
        with self.assertRaisesRegex(ValueError, "体表底色"):
            apply_body_base_color(self.document, self.metadata)
        self.assertEqual(self.document, original)


class HairShadowDepthAssemblyTests(unittest.TestCase):
    def setUp(self):
        self.material = {
            "name": "M_hairshadow_common_04",
            "alphaMode": "BLEND",
            "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}},
            "extras": {
                "azureRenderMaterial": {"class": "overlay", "composite": {"schemaVersion": 1, "mode": "multiply"}},
                "nativeCharacterProfileSource": {"floats": {"_EnablePreDepthPass": 1}},
            },
        }

    def test_hair_shadow_uses_face_receiver_and_nearest_depth(self):
        from prepare_atrium_controls import apply_hair_shadow_depth

        expected = copy.deepcopy(self.material)
        expected["extras"]["azureRenderMaterial"]["composite"].update(receiver="face", depthPrepass=True)
        apply_hair_shadow_depth(self.material)
        apply_hair_shadow_depth(self.material)
        self.assertEqual(self.material, expected)

    def test_missing_source_depth_opt_in_preserves_material(self):
        from prepare_atrium_controls import apply_hair_shadow_depth

        self.material["extras"]["nativeCharacterProfileSource"]["floats"]["_EnablePreDepthPass"] = 0
        expected = copy.deepcopy(self.material)
        with self.assertRaisesRegex(ValueError, "蒙皮发影"):
            apply_hair_shadow_depth(self.material)
        self.assertEqual(self.material, expected)


class ControlReportTests(unittest.TestCase):
    def setUp(self):
        self.report = {
            "routeFrames": [{"frame": number} for number in range(1, 781)],
            "fixedSteps": 779,
            "replayedActions": 19,
        }

    def test_rejects_duplicate_frame_before_checking_camera(self):
        self.report["routeFrames"].append({"frame": 780})
        with self.assertRaisesRegex(ValueError, "780 consecutive frames"):
            verify(self.report)

    def test_rejects_out_of_order_frames_before_checking_camera(self):
        frames = self.report["routeFrames"]
        frames[10], frames[11] = frames[11], frames[10]
        with self.assertRaisesRegex(ValueError, "780 consecutive frames"):
            verify(self.report)

    def test_rejects_missing_simulation_steps_before_checking_camera(self):
        self.report["fixedSteps"] = 778
        with self.assertRaisesRegex(ValueError, "one simulation step per replay frame"):
            verify(self.report)


if __name__ == "__main__":
    unittest.main()
