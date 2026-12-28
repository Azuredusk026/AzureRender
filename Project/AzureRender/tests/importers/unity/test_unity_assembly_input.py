"""Check boundaries between a prepared source Canvas and package assembly."""
from pathlib import Path
from tempfile import TemporaryDirectory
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
        from unittest.mock import patch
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
