import math
import unittest

from native_render.atrium_sight import edge_response, measure_sight


class SightTests(unittest.TestCase):
    def test_fence_between_camera_and_target(self):
        actor = dict(node="pilot", position=[0, 0, 0])
        row = dict(characters=[actor], camera=[0, 1, 4], target=[.2, 1, 0])
        fence = [[[-1, 0, 2], [1, 0, 2], [0, 1, 2]]]
        audit = measure_sight([row], fence, "pilot", [.1, 1.5])
        self.assertEqual(audit["blockedFrames"], [1, 0])
        self.assertAlmostEqual(audit["peakHorizontalLagM"], .2)
        row["camera"] = [0, 1, -4]
        self.assertEqual(measure_sight([row], fence, "pilot", [.1])["blockedFrames"], [0])

    def test_invalid_mesh_and_profile(self):
        with self.assertRaises(ValueError):
            measure_sight([{}], [], "hero", [.2])
        for fade in (0, 2, float("nan")):
            with self.assertRaises(ValueError):
                edge_response(.7, 1, .1, fade)
        with self.assertRaises(ValueError):
            edge_response(.7, 1, math.pi, .1)

    def test_projection_symmetry_and_saturation(self):
        args = math.pi / 2, 1
        self.assertAlmostEqual(edge_response(*args, math.pi / 4, .8)["edgeWeight"], .625)
        self.assertEqual(edge_response(*args, .2, .2), edge_response(*args, -.2, .2))
        self.assertEqual(edge_response(*args, .2, .05)["edgeWeight"], 1)
