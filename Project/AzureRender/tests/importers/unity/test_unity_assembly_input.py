"""Check boundaries between a prepared source Canvas and package assembly."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_source import Project


class AssemblyInput(unittest.TestCase):
    def setUp(self):
        temp = TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name).resolve()
        self.package = root / "project"
        self.out = self.package / "assets"
        self.out.mkdir(parents=True)
        source = root / "source" / "Assets"
        source.mkdir(parents=True)
        self.source = source / "source.unity"
        self.source.write_bytes(b"scene")
        self.project = Project(source.parent, index=False)
        self.project.read(self.source)
        self.index = self.package / "unity-import.json"
        self.index.write_bytes(b"{}")
        self.state = root / "inputs.data"
        self.spec = {"runtime": "abc", "scene": "Assets/source.unity"}
        self.table = self.out / "unity-canvas-001-123.azluadata"
        self.table.write_bytes(b"view")
        self.doc = {"table": "assets:/" + self.table.name, "rml": "assets:/scene.rml"}
        (self.out / "scene.rml").write_bytes(b"abc")

    def cache(self):
        from unity_assembly_input import AssemblyInput
        return AssemblyInput(self.state, self.package, self.project, self.spec)

    def test_resume_replays_only_original_compiler_owned_inputs(self):
        state = self.cache()
        self.assertIsNone(state.restore())
        state.record([self.doc], {"strings": {"x": "hello"}}, {"table": "source"})
        self.table.write_bytes(b"edited by post-processing")
        inputs = self.cache().restore()
        self.assertEqual(inputs[1]["strings"]["x"], "hello")
        self.assertEqual(inputs[0][0]["table"], self.doc["table"])
        self.assertEqual(self.table.read_bytes(), b"view")
        (self.out / "scene.rml").write_bytes(b"different")
        self.assertIsNone(self.cache().restore())

    def test_screen_textures_are_verified_before_canvas_restore(self):
        png = self.out / "screen-0902.png"
        png.write_bytes(b"timeline")
        self.cache().record([self.doc], {}, {})
        self.table.write_bytes(b"published")
        png.write_bytes(b"wrong curve")
        self.assertIsNone(self.cache().restore())
        self.assertEqual(self.table.read_bytes(), b"published")

    def test_source_hash_configuration_and_manifest_invalidate_before_restore(self):
        state = self.cache()
        state.record([self.doc], {}, {})
        self.table.write_bytes(b"old")
        self.spec["runtime"] = "changed"
        self.assertIsNone(self.cache().restore())
        self.spec["runtime"] = "abc"
        self.index.write_bytes(b"result")
        self.assertIsNone(self.cache().restore())
        self.index.write_bytes(b"{}")
        self.source.write_bytes(b"other")
        self.assertIsNone(self.cache().restore())
        self.assertEqual(self.table.read_bytes(), b"old")

    def test_only_deferred_modules_can_change_between_stages(self):
        # A second phase may introduce new behavior without changing any
        # input to the original compilation. Runtime source is always input.
        revision = {"unity_assembly_input.py": "1", "unity_source.py": "2",
                    "deferred_backend.py": "3", "test.lua": "4"}
        with patch("unity_assembly_input._revision", side_effect=lambda: revision.copy()):
            inputs = self.cache()
            inputs.record([self.doc], {"original": True}, {})
            revision["deferred_backend.py"] = "x"
            self.assertTrue(self.cache().restore()[1]["original"])
            for key in ("unity_source.py", "test.lua", "added.py"):
                with self.subTest(key=key):
                    before = revision.copy()
                    revision[key] = "new"
                    self.table.write_bytes(b"partial")
                    self.assertIsNone(self.cache().restore())
                    self.assertEqual(self.table.read_bytes(), b"partial")
                    revision.clear()
                    revision.update(before)
            del revision["deferred_backend.py"]
            self.assertIsNone(self.cache().restore())

    def test_legacy_and_incomplete_manifests_cannot_skip_input_validation(self):
        from unity_assembly_input import _compatible
        old = {"unity_assembly_input.py": "1", "backend.py": "2", "stage.lua": "3"}
        new = {**old, "backend.py": "4"}
        self.assertTrue(_compatible(old, old, None))
        for producers in (None, [], ["unity_assembly_input.py"], ["stage.lua"], [None], ["missing.py"]):
            with self.subTest(producers=producers):
                self.assertFalse(_compatible(old, new, producers))

    def test_changed_compiler_during_preparation_fails_closed(self):
        state = self.cache()
        state.stamp["compiler"]["unity_source.py"] = "invalid"
        with self.assertRaisesRegex(ValueError, "changed"):
            state.record([self.doc], {}, {})
        self.assertFalse(self.state.exists())

    def test_never_follows_external_targets_or_replaces_an_unrelated_file(self):
        state = self.cache()
        with self.assertRaises(ValueError):
            state.record([dict(self.doc, rml="assets:/../unity-import.json")], {}, {})
        self.state.write_bytes(b"owned file")
        with self.assertRaises(ValueError):
            self.cache().restore()
        self.assertEqual(self.state.read_bytes(), b"owned file")
        self.state = self.out / "cache"
        with self.assertRaises(ValueError):
            self.cache()

    def test_full_scene_assembly_resumes_without_recompiling_and_preserves_the_manifest(self):
        from augment_package import augment_package
        from compile import compile_project
        source = Path(__file__).resolve().parent / "fixture"
        root = self.package.parent
        runtime = root / "config.json"
        runtime.write_bytes(b'{"schemaVersion": 1}')
        output = root / "gallery"
        compile_project(source, "Assets/Gallery.unity", output)
        args = (output, source, "Assets/Gallery.unity", runtime)
        report = output / "unity-import.json"
        original = report.read_bytes()
        result = augment_package(*args, assembly_cache=self.state, prepare_only=True)
        self.assertTrue(result["prepared"])
        self.assertEqual(original, report.read_bytes())
        with patch("augment_package.compile_canvases", side_effect=AssertionError("unexpected recompilation")):
            resumed = augment_package(*args, assembly_cache=self.state)
        self.assertEqual(resumed["outputs"], augment_package(*args)["outputs"])
