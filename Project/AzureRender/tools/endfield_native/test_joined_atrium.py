import copy
import json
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
