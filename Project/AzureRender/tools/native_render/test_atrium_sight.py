import math
import unittest

from native_render.atrium_sight import boundary_steps, edge_response, measure_sight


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

    def test_edge_step_on_world_points(self):
        rows = [dict(camera=[x, 0, 0], target=[x, 0, -1], viewFovRadians=math.pi / 2)
                for x in (0, .1)]
        steps = boundary_steps(rows, [[1, 0, -1], [0, 0, 1]], 1, [.1, .2])
        self.assertEqual([s["samples"] for s in steps], [1, 1])
        self.assertAlmostEqual(steps[0]["p95"], .5)
        self.assertAlmostEqual(steps[1]["p95"], .25)
        with self.assertRaises(ValueError):
            boundary_steps(rows, [[0, 0, 1]], 1, [.1])
