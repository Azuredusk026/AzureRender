import engine_paths
import hashlib
import unittest
from pathlib import Path
import subprocess
import sys
import json
from tempfile import TemporaryDirectory


class CapturedPhasePatchTests(unittest.TestCase):
    def run_fit(self, ages, start=None):
        animator = {"asset": "clips:/lift.json", "state": "flow"}
        if start is not None:
            animator["startTime"] = start
        level = {"nodes": [{"id": "other"}, {"id": "lift", "resourceId": "motion",
                 "components": {"azure.animator": {"data": animator}}}],
                 "resources": [{"id": "motion", "asset": "clips:/test.glb"}]}
        emitter = {"name": "test", "identity": ["source", 1], "file": "test.glb",
                   "timing": {"wall_emission_interval": 2}}
        instances = [{"event": 4, "instance": i, "best": {
            "identity": emitter["identity"], "age": age, "simulationSpeed": 2}}
            for i, age in enumerate(ages)]
        with TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "test.glb").write_bytes(b"fixture")
            emitter["sha256"] = hashlib.sha256(b"fixture").hexdigest()
            for name, value in [("level", level), ("batch", {"emitters": [emitter]}),
                                ("matches", {"instances": instances})]:
                (root / name).write_text(json.dumps(value), encoding="utf8")
            return subprocess.run([sys.executable, str((engine_paths.TOOLS / 'cli/assets/fit_captured_emitter_phase.py')), "--level", str(root / "level"),
                "--batch", str(root / "batch"), "--matches", str(root / "matches"),
                "--node", "lift", "--emitter", "test", "--max-error-seconds", ".05"],
                text=True, capture_output=True)

    def test_wraps_across_birth_and_targets_selected_node(self):
        result = self.run_fit([3.98, 4.02, 8.04])
        self.assertEqual(result.returncode, 0, result.stderr)
        patch = json.loads(result.stdout)
        self.assertEqual(patch[0], {"op": "test", "path": "/nodes/1/id", "value": "lift"})
        self.assertEqual(patch[-1]["path"], "/nodes/1/components/azure.animator/data/startTime")
        self.assertAlmostEqual(patch[-1]["value"], .01)

    def test_rejects_inconsistent_phases(self):
        self.assertIn("residual", self.run_fit([1, 2, 4]).stderr)

    def test_preserves_existing_phase(self):
        self.assertIn("already", self.run_fit([1, 5], start=.4).stderr)
