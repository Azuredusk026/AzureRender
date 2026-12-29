"""Numerical and geometry checks for the static horizontal receiver."""

import unittest

import numpy as np

from tools.npr_room.room_shadow_receiver import bake


class ShadowReceiverTests(unittest.TestCase):
    def setUp(self):
        self.table = np.array([[[0, 0, 0], [0, 0, 1], [1, 0, 1]],
                               [[0, 0, 0], [1, 0, 1], [1, 0, 0]]], dtype=float)
        self.box = self.table * .1 + [.45, .2, .45]
        self.lamp = [.5, 1, .5]

    def mask(self, lamp=None, caster=None, **settings):
        return np.asarray(bake(self.table, self.box if caster is None else caster,
                               self.lamp if lamp is None else lamp, width=128, depth=128, **settings)[2])

    def test_projection_follows_light_and_contact(self):
        base = self.box.copy()
        left = self.mask([.1, 1, .5])
        right = self.mask([.9, 1, .5])
        x = np.arange(128)
        self.assertGreater((x * left).sum() / left.sum(), 72)
        self.assertLess((x * right).sum() / right.sum(), 56)
        np.testing.assert_array_equal(self.box, base)
        self.assertEqual(self.mask(caster=self.box - [0, .3, 0]).max(), 0)
        self.assertEqual(self.mask(caster=self.box + [0, 1, 0]).max(), 0)

    def test_coverage_and_penumbra(self):
        hard = self.mask(radius=0)
        soft = self.mask(radius=.25)
        self.assertGreater(np.count_nonzero(soft), np.count_nonzero(hard))
        self.assertEqual(self.mask(weight=0).max(), 0)
        self.assertGreater(self.mask()[64, 64], self.mask(caster=self.box - [0, .3, 0], shallow=self.box)[64, 64])
        np.testing.assert_array_equal(self.mask(shallow=self.box), self.mask())

    def test_contiguous_bevel_and_stable_uv(self):
        bevel = [[1, 0, 0], [1, 0, 1], [1.01, -.005, 1]]
        mesh = np.vstack((self.table, [bevel]))
        xyz, uv, _ = bake(mesh, self.box, self.lamp, width=32, depth=32)
        self.assertEqual(xyz.shape, (9, 3))
        np.testing.assert_array_equal(xyz[5], xyz[6])
        np.testing.assert_array_equal(xyz[4], xyz[7])
        np.testing.assert_array_equal(uv[4], uv[7])
        self.assertTrue(np.isfinite(uv).all())

    def test_invalid_inputs(self):
        for lamp in ([0, 0, 0], [0, 1], [0, np.nan, 0]):
            with self.subTest(lamp=lamp), self.assertRaises(ValueError):
                self.mask(lamp)
        for setting in ({"radius": -1}, {"weight": 1.1}):
            with self.assertRaises(ValueError):
                self.mask(**setting)
        with self.assertRaises(ValueError):
            bake(self.table[:, ::-1], self.box, self.lamp)
        with self.assertRaises(ValueError):
            bake(self.table, [], self.lamp)


if __name__ == "__main__":
    unittest.main()
