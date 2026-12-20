import math
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np

from . import atrium_temporal_probe as probe


class TemporalProbeTests(unittest.TestCase):
    def test_ray_reprojection_tracks_camera_yaw(self):
        lens = dict(verticalFovRadians=math.pi / 2, offsetNdc=[0., 0.])
        size = (201, 101)
        a = probe.ray_basis([0., 0., 0.], lens, size)
        np.testing.assert_allclose(a @ [100, 50, 1], [0, 0, -1], atol=1.e-12)
        b = probe.ray_basis([0., 8., 0.], lens, size)
        transform = np.linalg.solve(b, a)
        xy, mask = probe.maps(transform, [100, 50, 101, 51], size)
        self.assertTrue(mask[0, 0])
        np.testing.assert_allclose(xy[0, 0], [100 + 50.5 * math.tan(math.radians(8)), 50], atol=1.e-5)
        _, mask = probe.maps(-transform, [100, 50, 101, 51], size)
        self.assertFalse(mask.any())
        with self.assertRaises(ValueError):
            probe.maps(transform, [-1, 1, 2, 10], size)

    def test_projection_offset_and_unusable_inputs(self):
        lens = dict(verticalFovRadians=1., offsetNdc=[-.25, .10])
        basis = probe.ray_basis([0, 0, 0], lens, [100, 80])
        np.testing.assert_allclose(basis @ [37., 43.5, 1.], [0, 0, -1], atol=1.e-12)
        for bad in ({"verticalFovRadians": 0}, {"projection": "orthographic"}, {"offsetNdc": [0., np.inf]}):
            with self.assertRaises(ValueError):
                probe.ray_basis([0, 0, 0], {**lens, **bad}, [100, 80])
        for samples in ([], [0., np.nan]):
            with self.assertRaises(ValueError):
                probe.summarize(samples)
        self.assertEqual(probe.summarize([1, 2, 3, 4])["p95"], 4.)

    def test_delayed_camera_cycle(self):
        self.assertEqual([probe.yaw(i) for i in (0, 1, 17, 33, 34)], [0., 0., 8., 0., 0.])
        for frame in range(1, 17):
            self.assertAlmostEqual(probe.yaw(frame), probe.yaw(34 - frame))

    def test_missing_frame_or_different_geometry_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = Path(tmp)
            (folder / "frames").mkdir()
            for name in ("frames/capture_manifest.json", "runtime.json"):
                (folder / name).write_text("{}", encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Frame identity"):
                probe.series(folder, True, False)
        keys = ("cameraLens", "qaCameraPosition", "cameraUp", "qaCameraTarget", "viewFogMatch",
                "sceneTriangles", "skinnedVertices", "bloomSettings", "gradeSettings")
        a = {k: 1 for k in keys}
        a.update(qaIsolation="beauty", viewFogMatch="matched")
        bounds = dict.fromkeys(["wallL", "wallR", "canopy", "glass", "reflect", "floorL", "floorR"], [0, 0, 4, 4])
        with patch.object(probe, "measure", side_effect=[(a, {}), (dict(a, sceneTriangles=2), {})]):
            with self.assertRaisesRegex(ValueError, "Different sceneTriangles"):
                probe.compare(None, None, False, bounds, [0, 0, 0])
        with patch.object(probe, "measure", return_value=(a, {})) as measure:
            data = probe.compare(None, None, False, bounds, [0, 0, 0], temporal_control=True)
            self.assertIn("control", data)
            self.assertTrue(all(call.args[1] is False for call in measure.call_args_list))


if __name__ == "__main__":
    unittest.main()
