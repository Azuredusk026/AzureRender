"""Boundary and integrity checks for the half-resolution reflection comparison."""

import json
import tempfile
import unittest
from pathlib import Path

import numpy as np

from .atrium_projected_inputs import coordinates, eligibility, load_inputs, reconstruct, repack, unpack


class ProjectionInputsTests(unittest.TestCase):
    def test_fixed_coordinates(self):
        for size in [1, 2, 9, 17, 513, 1440, 2560, 8192]:
            for target in (size, max(1, size//2)):
                point = coordinates(size, target, 21)
                self.assertEqual(point.size, target)
                self.assertTrue((np.diff(point) > 0).all() and point.min() >= 0 and point.max() < size)
                np.testing.assert_array_equal(coordinates(size, target, 21, True), size-1-point[::-1])
                center = np.array([int((i+.5)*size/target) for i in range(target)])
                np.testing.assert_array_equal(coordinates(size, target, 0), center)
        self.assertTrue(np.any(coordinates(2560, 1280, 21) != coordinates(2560, 1280, 0)))

    def test_nonrepresentable_shapes(self):
        for args in [(0, 1, 21), (8193, 4096, 21), (15, 8, 21), (14, 7, 9), (8, 4, 24)]:
            with self.subTest(args=args), self.assertRaises(ValueError):
                coordinates(*args)
        with self.assertRaises(ValueError):
            reconstruct(np.zeros((3, 4)), np.zeros((4, 3)), None, None, None)

    def test_fold_and_flag_bits(self):
        rng = np.random.default_rng(821)
        raw = rng.integers(0, 2**32, 4096, dtype="<u4")
        raw[:4] = [0, 1023, 1023 << 10, (1 << 20)-1]
        normal, roughness = unpack(raw)
        np.testing.assert_allclose(np.linalg.norm(normal, axis=1), 1.)
        packed = repack(normal, roughness)
        self.assertFalse((packed >> 30).any())
        np.testing.assert_array_equal(packed >> 20, (raw >> 20) & 1023)
        np.testing.assert_allclose(unpack(packed)[0], normal, atol=1.e-8)
        np.testing.assert_array_equal(repack(*unpack(packed)), packed)

    def test_roughness_and_incidence(self):
        camera = np.zeros((16, 4))
        camera[:3, :3] = np.eye(3)
        camera[15, 2] = -1.
        lens = np.zeros((3, 4))
        lens[2, 2] = 1.
        trace = np.array([[1, 1, 1, 1], [0, .1, 2, -1]])
        n = np.array([[0., 1., 0.]]*5+[[0., 0., 1.]])
        r = np.array([.05, .28, .3, .6, .4, .1])
        z = np.array([.001, 1., 1., 1., .005, 1.])
        axis = np.zeros(len(z))
        budget, weight = eligibility(n, r, z, axis, axis, camera, lens, trace)
        np.testing.assert_array_equal(budget, [255, 255, 2, 0, 0, 0])
        np.testing.assert_allclose(weight, [1, .896, .84375, 0., 0., 0.], atol=1.e-8)

    def test_unknown_receipt_fails_before_reading_planes(self):
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            fake = dict(frame=3534, status="passed", warnings=[], planes={},
                        events={"8691": {"stages": {"8691-cs": {}}}})
            (folder/"receipt.json").write_text(json.dumps(fake), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "bindings"):
                load_inputs(folder)


if __name__ == "__main__":
    unittest.main()
