import json
from pathlib import Path
import unittest

import numpy as np

from player_check import contact_metrics
from fit_landing import Source, fit, fit_bytes, keys, solve


class LandingTests(unittest.TestCase):
    def test_separate_launch_running_and_ground_contact(self):
        samples = [[-.002, 0], [.3, .4], [.07, .0005], [.0006, .0005]]
        result = contact_metrics(samples, 1, 2)
        self.assertEqual(result["belowPlaneMm"], [[1, -2]])
        self.assertAlmostEqual(result["jumpMinMm"], .5)
        self.assertAlmostEqual(result["bothFeetMaxMm"], .6)
        self.assertAlmostEqual(result["landingRangeMm"][1], .5)
        samples[3][0] = .04
        self.assertGreater(contact_metrics(samples, 1, 2)["bothFeetMaxMm"], 1)
        samples[1][1] = -.1
        self.assertLess(contact_metrics(samples, 1, 2)["jumpMinMm"], 0)

    def test_unreachable_ankle_is_rejected(self):
        world = [np.eye(4) for _ in range(4)]
        world[1][1, 3] = -1
        world[2][1, 3] = -2
        with self.assertRaises(ValueError):
            solve(world, [3, 0, 1, -1], [0, 1, 2], np.array([0, -3, 0]), np.eye(3))

    def test_invalid_input_is_rejected_before_parsing(self):
        with self.assertRaises(ValueError):
            fit(b"wrong", {"sha256": "other"}, .01)

    def test_public_clip_preserves_arms_and_plants_both_soles(self):
        project = Path(__file__).resolve().parents[2] / "tests/fixtures/character-codecs"
        rig = json.loads((project/"rig.json").read_bytes())
        original = (project/"assets/courier.glb").read_bytes()
        result, report = fit_bytes(original, rig, .0145)
        self.assertGreaterEqual(np.min(report["jump-air"]["after"]), .014499)
        np.testing.assert_allclose(report["jump-land"]["after"], .0145, atol=1e-6)
        src, dst = Source(original), Source(result)
        self.assertEqual(src.g, dst.g)
        legs = {name.split("/")[-1] for label, name in rig["bones"].items()
                if label.endswith(("Leg", "Foot", "Toes"))}
        for clip in src.g["animations"]:
            name = clip["name"]
            out = keys(dst, name)
            for key, data in keys(src, name).items():
                joint, slot = key
                bone = src.g["nodes"][joint]["name"]
                if name not in report or (bone not in legs and (bone, slot) != ("pelvis", 0)):
                    np.testing.assert_array_equal(out[key], data)


if __name__ == "__main__":
    unittest.main()
