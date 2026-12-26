"""Check the opt-in expression and native reference copy without private assets."""

from pathlib import Path
import runpy
import shutil
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

import run


PROJECT = run.PROJECT
VERIFY = runpy.run_path(str(PROJECT / "verify.py"))["verify_pose"]
CHOICE = run.read(PROJECT / "npr-study.json")["posePreset"]
PRESET = Path("config") / ("expression-" + CHOICE["name"] + ".json")


class PortraitTests(unittest.TestCase):
    def setUp(self):
        temporary = TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.project = self.root / "project"
        (self.project / "assets/local").mkdir(parents=True)
        (self.project / "config").mkdir()
        for path in ["project.azureproject", "config/engine-settings.json", "assets/idle.json", PRESET]:
            shutil.copyfile(PROJECT / path, self.project / path)
        run.write(self.project / "inputs.json", {"files": []})

    def test_binding(self):
        VERIFY(self.project, CHOICE)
        for key, damage in [
            ("eye", lambda p: p["morphs"][0].update(weight=1)),
            ("duplicate", lambda p: p["bones"][1].update(p["bones"][2])),
            ("head", lambda p: p["bones"][0].update(rotation=[0, 0, 0, 1])),
            ("lips", lambda p: p["bones"][1].update(translation=[0, 1, 0])),
        ]:
            with self.subTest(key=key):
                pose = run.read(PROJECT / PRESET)
                damage(pose)
                run.write(self.project / PRESET, pose)
                with self.assertRaises(ValueError):
                    VERIFY(self.project, CHOICE)

    def reference(self, manifest):
        run.write(self.project / "npr-study.json", manifest)
        with patch.object(run, "PROJECT", self.project):
            return run.native_reference(self.root, True)

    def test_reference_contains_preset(self):
        copy = self.reference({"posePreset": CHOICE})
        self.assertEqual((copy / PRESET).read_bytes(), (PROJECT / PRESET).read_bytes())
        self.assertEqual(run.read(copy / "npr-study.json")["posePreset"], CHOICE)

    def test_no_implicit_preset(self):
        self.assertFalse((self.reference({}) / PRESET).exists())

    def test_reference_rejects_path(self):
        with self.assertRaisesRegex(ValueError, "preset name"):
            self.reference({"posePreset": {"name": "../../invalid"}})


if __name__ == "__main__":
    unittest.main()
