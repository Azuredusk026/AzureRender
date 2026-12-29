"""Verify default project entry points without requiring an Unreal installation."""
import engine_paths
from contextlib import redirect_stderr
import io
import json
from pathlib import Path
import runpy
import sys
import tempfile
import unittest
from unittest.mock import patch

from character_test_fixture import copy_asset_fixture, copy_courtyard_fixture
from cli.assets.create_editor_tutorial import prepare_empty
from mannequin.samples import MOUNT, SAMPLES, copy_example, require_import


class CharacterSampleTests(unittest.TestCase):
    def test_required_mount(self):
        for name, folder in SAMPLES.items():
            with self.subTest(name=name):
                project = json.loads((folder / "project.azureproject").read_bytes())
                self.assertEqual(project["mounts"], [{"name": "assets", "path": MOUNT}])

    def test_missing_import_stops_before_writing(self):
        commands = [
            ("create_playable_project.py", []),
            ("create_third_person_project.py", []),
            ("create_editor_tutorial.py", []),
            ("create_managed_project.py", ["--workflow", "controller", "--backend", "coreclr",
                                           "--player", "unused", "--artifacts", "unused"]),
        ]
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with patch.dict(SAMPLES, {name: root / name for name in SAMPLES}):
                for filename, extra in commands:
                    path = engine_paths.TOOLS / 'cli/assets' / filename
                    output = root / filename.removesuffix(".py")
                    argv = [str(path), "--output", str(output), *extra]
                    err = io.StringIO()
                    with self.subTest(filename=filename), patch.object(sys, "argv", argv), redirect_stderr(err):
                        with self.assertRaises(SystemExit) as raised:
                            runpy.run_path(str(path), run_name="__main__")
                        self.assertEqual(raised.exception.code, 2)
                        self.assertIn("tools/mannequin/prepare.py", err.getvalue())
                        self.assertFalse(output.exists())

    def test_missing_guide_rejects_partial_install(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with patch.dict(SAMPLES, {"Exploration": root}):
                assets = root / MOUNT
                assets.mkdir(parents=True)
                (assets.parent / "project.azureproject").write_text("{}")
                for name in ("manny.glb", "manny.json"):
                    (assets / name).touch()
                with self.assertRaisesRegex(FileNotFoundError, "manny-guide.glb"):
                    require_import("Exploration")
                with self.assertRaises(FileNotFoundError):
                    copy_example("Exploration", root / "copy")
                self.assertFalse((root / "copy").exists())

    def test_empty_tutorial_keeps_prefab_dependencies_and_successor(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            source, out = root / "source", root / "empty"
            assets = source / MOUNT
            assets.mkdir(parents=True)
            (assets.parent / "project.azureproject").write_text('{"id":"original"}')
            (assets.parent / "EXPLORATION-DESIGN.json").write_text("{}")
            (source / "QUALITY.json").write_text("{}")
            dependencies = ["manny.glb", "manny-guide.glb", "manny.json", "idle.json",
                            "environment/relic.glb", "platformer/platformer.azurelevel"]
            for entry in dependencies:
                path = assets / entry
                path.parent.mkdir(parents=True, exist_ok=True)
                path.touch()
            with patch.dict(SAMPLES, {"Exploration": source}):
                prepare_empty(out)
            self.assertNotEqual(json.loads((out / "project.azureproject").read_bytes())["id"], "original")
            self.assertEqual(json.loads((out / "assets/exploration.azurelevel").read_bytes())["nodes"], [])
            self.assertTrue(all((out / "assets" / entry).is_file() for entry in dependencies))
            self.assertFalse((out / "QUALITY.json").exists())
            self.assertFalse((out / "EXPLORATION-DESIGN.json").exists())

    def test_editor_fixture_uses_only_its_own_assets(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for name, mount in (("exploration", MOUNT), ("scene_inspector", "assets")):
                with self.subTest(name=name):
                    source = root / name
                    assets = source / "assets"
                    assets.mkdir(parents=True)
                    (assets / "scene.azurelevel").write_text("{}", encoding="utf-8")
                    (assets / "scene.azmeta").touch()
                    (source / ".azure").mkdir()
                    (source / ".azure" / "cache").touch()
                    descriptor = source / "project.azureproject"
                    original = {"id": name, "startupScene": "assets:/scene.azurelevel",
                                "mounts": [{"name": "assets", "path": mount}]}
                    descriptor.write_text(json.dumps(original), encoding="utf-8")
                    out = root / "copies" / name
                    copy_asset_fixture(source, out)
                    copied = json.loads((out / "project.azureproject").read_bytes())
                    self.assertEqual(copied, dict(original, mounts=[{"name": "assets", "path": "assets"}]))
                    self.assertEqual(json.loads(descriptor.read_bytes()), original)
                    self.assertTrue((out / "assets/scene.azurelevel").is_file())
                    self.assertFalse((out / ".azure").exists())
                    self.assertFalse(list(out.rglob("*.azmeta")))

    def test_isolated_reference(self):
        with tempfile.TemporaryDirectory() as tmp:
            output = Path(tmp) / "courtyard"
            copy_courtyard_fixture(output)
            config = json.loads((output / "project.azureproject").read_bytes())
            self.assertEqual(config["mounts"], [{"name": "assets", "path": "assets"}])
            self.assertTrue((output / "assets/locomotion.json").is_file())
            self.assertFalse((output / ".azure").exists())
            self.assertFalse(list(output.rglob("*.glb")))


if __name__ == "__main__":
    unittest.main()
