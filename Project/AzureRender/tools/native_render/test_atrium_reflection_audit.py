import hashlib
import unittest

import numpy as np

from .atrium_reflection_audit import bilinear, set_weight, texture, verify_mix


class ReflectionEnergyTests(unittest.TestCase):
    def test_crop_direction_and_identity(self):
        raw = np.array([1, 2, 3, 4, 5, 6], np.uint8)
        rec = dict(resource="ResourceId::15777", bounds=[3, 7, 6, 9],
                   sha256=hashlib.sha256(raw.tobytes()).hexdigest())
        data = {"weight_packed": raw}
        self.assertEqual(texture(data, rec, "weight", 15777, "u1").tolist(),
                         [[4, 5, 6], [1, 2, 3]])
        with self.assertRaises(ValueError):
            texture(data, rec, "weight", 15925, "u1")
        raw[0] = 3
        with self.assertRaises(ValueError):
            texture(data, rec, "weight", 15777, "u1")

    def test_half_resolution_centers_and_halo(self):
        arr = np.array([[8., 4.], [2., 1.]])
        expected = (9*8+3*4+3*2+1)/16
        self.assertEqual(bilinear(arr, (10, 7), (21, 15)), expected)
        self.assertTrue(np.allclose(bilinear(arr[..., None]*[1, 2, 4], (10, 7), (21, 15)),
                                    np.array([1, 2, 4])*expected))
        for p in ((20, 15), (21, 14), (23, 16), (np.nan, 14)):
            with self.assertRaises(ValueError):
                bilinear(arr, (10, 7), p)

    def test_probe_and_screen_mix(self):
        self.assertEqual(verify_mix([0, 0, 1], [2, 0, 0], .75, [1.5, 0, .25]), 0)
        for alpha in (1.1, -1, .3):
            with self.assertRaises(ValueError):
                verify_mix([0, 0, 1], [2, 0, 0], alpha, [1.5, 0, .25])
        with self.assertRaises(ValueError):
            verify_mix([np.nan, 0, 1], [2, 0, 0], 1, [2, 0, 0])

    def test_weight_keeps_receiver_settings(self):
        spec = dict(algorithm="projected", enabled=True, strength=.5, maxSteps=128)
        scene = dict(renderSettings=dict(screenSpaceReflection=spec))
        for weight in (0., 1.):
            out = set_weight(scene, weight)
            self.assertEqual(out["renderSettings"]["screenSpaceReflection"], dict(spec, strength=weight))
        self.assertEqual(spec["strength"], .5)
        with self.assertRaises(ValueError):
            set_weight(scene, .77)
        spec["enabled"] = False
        with self.assertRaises(ValueError):
            set_weight(scene, 1.)
