import copy
import json
from pathlib import Path
import subprocess
import sys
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


class PortalCollisionMigrationTests(unittest.TestCase):
    def test_retired_option_reports_standard_source_before_opening_project(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            output = root / "output"
            script = Path(__file__).with_name("prepare_atrium_controls.py")
            result = subprocess.run(
                [sys.executable, "-B", str(script), str(root / "absent.azureproject"),
                 str(output), "--portal-pillars"], capture_output=True, text=True)
            self.assertEqual(result.returncode, 2, result.stderr)
            self.assertIn("physics-production/atrium/playable.azureproject", result.stderr)
            self.assertFalse(output.exists())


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

    def test_legacy_switches_select_persistent_material_pairs(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            original = self.material.read_bytes()
            authored = Path(__file__).resolve().parents[2] / (
                "examples/endfield-atrium/production-materials/candidate/linear-display-materials")
            switches = {"cloth_depth": 3, "hair_shadow_depth": 10, "body_base_color": 0}
            for switch, index in switches.items():
                with self.subTest(switch=switch):
                    project = prepare(source, root / switch, **{switch: True})
                    folder = project.parent / "assets/linear-display-materials"
                    for name in (f"material-{index}.azurematerial", f"material-{index}.azurematerial.azmeta"):
                        self.assertEqual((folder / name).read_bytes(), (authored / name).read_bytes())
                    missing = set(switches.values()) - {index, 3}
                    self.assertTrue(all(not (folder / f"material-{j}.azurematerial").exists() for j in missing))
            self.assertEqual(self.material.read_bytes(), original)

    def test_follow_assembly_preserves_source_assets_and_graph(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            level = source.parent / "scene/playable.azurelevel"
            scene = json.loads(level.read_bytes())
            scene["nodes"][0]["components"] = {"azure.animator": {
                "version": 3, "data": {"asset": "candidate:/motion.json", "locomotion": True}}}
            level.write_text(json.dumps(scene), encoding="utf-8")
            document = {"schemaVersion": 2, "locomotion": {"samples": []}}
            graph = source.parent / "assets/motion.json"
            graph.write_text(json.dumps(document), encoding="utf-8")
            mesh = source.parent / "assets/geometry.glb"
            mesh.write_bytes(b"immutable fixture")
            profile = {"schemaVersion": 1}
            feet = root / "foot-plant.json"
            feet.write_text(json.dumps(profile), encoding="utf-8")

            result = prepare(source, root / "output", foot_plant_profile=feet,
                             camera_collision_radius=.14, link_immutable_inputs=True)
            staged = result.parent
            self.assertEqual(json.loads(graph.read_bytes()), document)
            self.assertEqual(json.loads((staged / "assets/motion.json").read_bytes()),
                             {**document, "footPlant": profile})
            self.assertTrue((staged / "assets/geometry.glb").samefile(mesh))
            new_level = json.loads((staged / "scene/playable.azurelevel").read_bytes())
            camera = new_level["nodes"][1]["components"]
            self.assertFalse(camera["azure.camera"]["data"]["enabled"])
            self.assertEqual(camera["azure.third-person-camera"]["data"]["collisionRadius"], .14)
            self.assertEqual(json.loads(level.read_bytes()), scene)

    def test_multiple_asset_sources_coalesce_identical_files(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            roots = (root / "private", root / "public")
            for directory in roots:
                candidate = directory / "candidate"
                candidate.mkdir(parents=True)
                (candidate / "motion.json").write_bytes(b'{"motion": 1}')
                (candidate / "motion.json.azmeta").write_bytes(b'{}')
            (roots[0] / "candidate/mask.dds").write_bytes(b"DDS fixture payload")
            (roots[0] / "candidate/mask.dds.azmeta").write_bytes(b'{}')
            project = prepare(source, root / "output", asset_source=roots)
            self.assertEqual((project.parent / "assets/motion.json").read_bytes(), b'{"motion": 1}')
            self.assertEqual((project.parent / "assets/mask.dds").read_bytes(), b"DDS fixture payload")

    def test_multiple_asset_sources_reject_differing_sidecars(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            source = self.make_project(root / "input", "17024246-ec8a-5c32-b68c-b6f1f9d8ff10")
            roots = (root / "private", root / "public")
            for index, directory in enumerate(roots):
                candidate = directory / "candidate"
                candidate.mkdir(parents=True)
                (candidate / "motion.json").write_bytes(b'{"motion": 1}')
                (candidate / "motion.json.azmeta").write_bytes(json.dumps({"id": index}).encode())
            with self.assertRaisesRegex(ValueError, "Multiple sources for staged asset: .*motion.json.azmeta"):
                prepare(source, root / "output", asset_source=roots)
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
