"""Grid spacing is derived from authored tetrahedron edges in world units."""
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_probes import tetrahedral_grid


class ProbeGridTests(unittest.TestCase):
    def grid(self, length=10, tip=4):
        points = np.array([[0., 0, 0], [1., 0, 0], [0., 1, 0], [0., 0, 1], [length, 0, 0]])
        values = np.zeros((len(points), 27))
        values[1, 0] = 1
        indices = np.array([[0, 1, 2, 3], [1, 2, 3, tip], [0, 2, 3, 0xffffffff]])
        return tetrahedral_grid(points, values, indices)

    def test_long_axis_keeps_the_local_irradiance_peak(self):
        _, step, dims, cells, valid, info = self.grid()
        self.assertEqual(step, .5)
        self.assertEqual(info["medianProbeSpacing"], 1.)
        self.assertEqual(list(dims), [21, 3, 3])
        self.assertTrue(valid[:3].all())
        np.testing.assert_allclose(cells[:3, 0], [0, .5, 1])
        self.assertEqual(info["finiteTetrahedra"], 2)

    def test_outliers_preserve_allocation_bound(self):
        self.assertEqual(list(self.grid(1000)[2]), [65, 2, 2])

    def test_missing_finite_vertex_fails_before_gather(self):
        for tip in (5, -3):
            with self.assertRaisesRegex(ValueError, "missing position"):
                self.grid(tip=tip)
