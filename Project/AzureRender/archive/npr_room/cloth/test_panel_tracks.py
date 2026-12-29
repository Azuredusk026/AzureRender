import unittest
from types import SimpleNamespace

import numpy as np

from tools.npr_room.cloth.bake_panels import bounded_tracks, seam_neighbours


class PanelTracksTest(unittest.TestCase):
    def test_seam_and_detached_lining(self):
        mesh = SimpleNamespace(
            position=np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 0],
                               [0, 0, 0.001], [-1, 0, 0], [0, -1, 0]]),
            triangles=np.array([[0, 1, 2], [3, 5, 6], [4, 5, 6]]),
        )
        self.assertEqual(seam_neighbours(mesh, [0]), [0, 1])
        for invalid in ([], [-1], [3], [True]):
            with self.assertRaises(ValueError):
                seam_neighbours(mesh, invalid)

    def test_temporal_ratios_and_seams(self):
        values = np.array([[[0.003, 0.004, 0], [0, 0, 0.002], [0.003, 0.004, 0]],
                           [[0.006, 0.008, 0], [0, 0, 0.001], [0.006, 0.008, 0]]])
        output = bounded_tracks(values, 0.006)
        self.assertLessEqual(np.linalg.norm(output.astype(np.float32), axis=2).max(), 0.006)
        np.testing.assert_array_equal(output[:, 0], output[:, 2])
        np.testing.assert_array_equal(output[:, 1], values[:, 1])
        np.testing.assert_array_equal(output[0, 0] * 2, output[1, 0])
        np.testing.assert_allclose(output[1, 0], [0.0036, 0.0048, 0], rtol=1.e-6)

    def test_invalid_track(self):
        values = np.zeros((2, 2, 3))
        for limit in (0, -1, np.nan, np.inf):
            with self.assertRaises(ValueError):
                bounded_tracks(values, limit)
        values[1, 0, 0] = np.nan
        with self.assertRaises(ValueError):
            bounded_tracks(values, 0.006)
