"""Fold separation on a hinged, split-seam strip independent of room assets."""

import unittest

import numpy as np

from tools.npr_room.garment_fold import align_normals, separate


class FoldTests(unittest.TestCase):
    def setUp(self):
        self.points = np.array([[.005, .04, 0.], [.005, .06, 0.], [.005, .04, .02],
                                [-.005, .04, 0.], [-.005, .06, 0.], [-.005, .04, .02],
                                [-.005, .04, 0.]])
        self.faces = np.array([[0, 1, 2], [6, 4, 5]])
        self.along = np.array([-.04]*3+[.04]*4)
        self.linear = np.tile(np.eye(3), (7, 1, 1))
        self.weight = np.ones(7)

    def solve(self, tip=(.1, 1., 0.), **overrides):
        params = dict(radius=.08, gap=.003, limit=.02)
        params.update(overrides)
        return separate(self.points, self.points, self.linear, self.faces, self.along, self.weight,
                        np.zeros(3), np.array([-.1, 1., 0.]), np.array(tip), **params)

    def test_opposing_layers_separate_and_preserve_welds(self):
        inc = self.solve()
        final = self.points+inc
        self.assertLess(final[:3, 0].max(), final[3:, 0].min())
        np.testing.assert_array_equal(inc[3], inc[6])
        self.assertLessEqual(np.linalg.norm(inc, axis=1).max(), .02)
        np.testing.assert_allclose(inc[:, 1:], 0., atol=1.e-10)

    def test_clearance_straight_and_pinned(self):
        np.testing.assert_array_equal(self.solve((.1, -1., 0.)), 0.)
        self.weight[3] = 0.
        np.testing.assert_array_equal(self.solve()[[3, 6]], 0.)
        self.points[:, 0] *= -1
        np.testing.assert_array_equal(self.solve(), 0.)

    def test_invalid_settings_and_geometry(self):
        with self.assertRaises(ValueError):
            self.solve(limit=.001)
        with self.assertRaises(ValueError):
            self.solve((0., 0., 0.))
        self.weight[0] = np.nan
        with self.assertRaises(ValueError):
            self.solve()

    def test_normals_respect_hemisphere_and_static_neighbors(self):
        n = np.tile([-.1, 1., 0.], (7, 1))
        active = np.arange(7) < 3
        d = align_normals(self.points, self.faces, self.linear, n, active)
        self.assertGreater((n+d)[:3, 0].mean(), 0.)
        np.testing.assert_array_equal(d[~active], 0.)
        np.testing.assert_allclose(np.linalg.norm((n+d)[active], axis=1), 1.)
