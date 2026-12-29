"""The playable importer profiles must already contain the approved native lighting preset."""
from copy import deepcopy
import json
from pathlib import Path
import sys
import unittest

TOOLS = Path(__file__).resolve().parents[3] / "tools"
sys.path.insert(0, str(TOOLS / "native_render"))
try:
    from lighting_profile import apply
finally:
    sys.path.pop(0)


def read(path):
    return json.loads(path.read_bytes())


class PublishedLighting(unittest.TestCase):
    def test_native_preview_can_target_source_ids_without_overriding_the_live_import(self):
        from compile import _load_runtime_config
        from tempfile import TemporaryDirectory
        profiles = TOOLS / "importers/unity/profiles"
        path = profiles / "roomscene_chiyin_runtime.json"
        runtime = read(path)
        windows = read(profiles / runtime["uiPresentation"]["scenery"]["profile"])
        materials = read(profiles / runtime["materialProfiles"])
        preset = read(TOOLS / "native_render/roomscene-lighting.json")
        self.assertCountEqual(preset["lightingScenarios"], runtime["uiPresentation"]["residentLighting"])
        self.assertFalse(preset.get("materials"))
        self.assertTrue(all(set(rule) == {"material", "class"} for rule in materials["rules"]))
        preview = deepcopy((runtime, windows, materials))
        apply(*preview, preset)
        self.assertEqual(preview[2], materials)
        for name, entry in preview[0]["lightingScenarios"].items():
            self.assertEqual(entry["mainLight"], preset["lightingScenarios"][name]["mainLight"])
            self.assertNotIn("characterFill", entry)
        with TemporaryDirectory() as tmp:
            published = Path(tmp) / path.name
            published.write_text(json.dumps(preview[0]), encoding="utf8")
            self.assertEqual(_load_runtime_config(published, 2 ** 20)[0], _load_runtime_config(path, 2 ** 20)[0])


class ProjectSettings(unittest.TestCase):
    def setUp(self):
        from tempfile import TemporaryDirectory
        from test_unity_import import HERE
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.source = HERE / "fixture"
        self.path = Path(tmp.name)
        self.runtime = self.path / "profile.json"
        self.package = self.path / "project"
        self.target = self.package / "config/engine-settings.json"
        self.scene = "Assets/Gallery.unity"

    def profile(self, values):
        self.runtime.write_text(json.dumps(dict(schemaVersion=1, projectSettings=values)), encoding="utf8")
        return self.runtime

    def test_settings_travel_with_the_project_and_refresh(self):
        from hashlib import sha256
        from test_unity_import import compile_project, augment_package
        initial = {"render.antiAliasing": 2, "render.ssaaLineFilter": True}
        report = compile_project(self.source, self.scene, self.package, runtime_config=self.profile(initial))
        key = "config/engine-settings.json"
        self.assertIn(key, report["outputs"])
        self.assertEqual(read(self.target), dict(schemaVersion=1, values=initial))
        self.assertEqual(report["outputs"][key], sha256(self.target.read_bytes()).hexdigest())
        values = {"runtime.maxFrameRate": 48}
        updated = augment_package(self.package, self.source, self.scene, self.profile(values))
        self.assertEqual(read(self.target)["values"], values)
        self.assertEqual(updated["outputs"][key], sha256(self.target.read_bytes()).hexdigest())
        cleared = augment_package(self.package, self.source, self.scene, self.profile({}))
        self.assertEqual(read(self.target)["values"], {})
        self.assertEqual(cleared["projectSettings"]["sha256"], cleared["outputs"][key])

    def test_reject_personal_and_malformed_settings(self):
        from unity_project import publish_settings
        for values in ([], {"editor.theme": "dark"}, {"render.mode": []},
                       {"input.device": None}, {"render.scale": float("inf")}):
            with self.subTest(values=values), self.assertRaises(ValueError):
                publish_settings(self.package, {"projectSettings": values})
        self.assertFalse(self.target.exists())

    def test_refresh_protects_locally_edited_settings(self):
        from test_unity_import import compile_project, augment_package
        compile_project(self.source, self.scene, self.package, runtime_config=self.profile({"render.antiAliasing": 2}))
        manifest = self.package / "unity-import.json"
        original = manifest.read_bytes()
        local = b'{"schemaVersion":1,"values":{"render.antiAliasing":3}}'
        self.target.write_bytes(local)
        with self.assertRaisesRegex(ValueError, "locally modified"):
            augment_package(self.package, self.source, self.scene, self.profile({}))
        self.assertEqual(self.target.read_bytes(), local)
        self.assertEqual(manifest.read_bytes(), original)
