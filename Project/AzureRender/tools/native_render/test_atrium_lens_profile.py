import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np

from . import atrium_lens_profile as lens


class InputFilterTests(unittest.TestCase):
    def setUp(self):
        self.cb = np.zeros((29, 4))
        self.cb[1] = [.5, .5, 0., 0.]
        self.cb[2] = [.5, 1, 1, 0]
        self.cb[4, :3] = [0, .5, 1]
        self.cb[24, 0] = .75
        self.scene = {"renderSettings": {"lensDispersion": [.004, .006],
                                         "gradeLut": {"schemaVersion": 1, "asset": "gi:/captured-3534.azlut"}}}

    def test_radial_falloff_is_linear_rgb(self):
        self.assertEqual(lens.coefficients(self.cb),
                         {"schemaVersion": 1, "radialFalloff": [.25, .125, 0], "sharpness": .75})

    def test_unsupported_modes(self):
        for row, col, value in [(1, 0, .4), (2, 1, 3), (2, 2, .2), (2, 3, 1), (4, 1, 1.1),
                                (24, 0, float("nan")), (24, 0, -.01), (2, 0, 1.01)]:
            invalid = self.cb.copy()
            invalid[row, col] = value
            with self.subTest(row=row, col=col), self.assertRaises(ValueError):
                lens.coefficients(invalid)

    def test_settings_are_exclusive_and_non_mutating(self):
        with patch.object(lens, "inspect", return_value=self.cb), patch.object(lens, "digest", return_value=lens.TABLE):
            result = lens.apply(self.scene, ".", ".")
            self.assertNotIn("inputFilter", self.scene["renderSettings"]["gradeLut"])
            self.assertEqual(result["renderSettings"]["gradeLut"]["inputFilter"], lens.coefficients(self.cb))
            with self.assertRaises(ValueError):
                lens.apply(result, ".", ".")
            self.scene["renderSettings"]["gradeLut"]["asset"] = "another.azlut"
            with self.assertRaises(ValueError):
                lens.apply(self.scene, ".", ".")

    def test_no_partial_or_substituted_program(self):
        receipt = {"frame": 3534, "status": "passed", "events": {"11393": {
            "targets": ["ResourceId::15929"], "stages": {"11393-ps": {"binary": "bad"}}}}}
        with tempfile.TemporaryDirectory() as folder, patch.object(lens, "read", return_value=receipt):
            with self.assertRaisesRegex(ValueError, "program"):
                lens.inspect(Path(folder))
            receipt["status"] = "insufficient"
            with self.assertRaisesRegex(ValueError, "Incomplete"):
                lens.inspect(folder)

    def test_detail_is_stable_at_black_and_clipped_highlights(self):
        values = np.array([[0, 0, 0], [.25, .25, .25], [1, 1, 1], [9, 2, 1.1]], dtype=float)
        neighbors = np.repeat(values[:, None, :], 4, axis=1)
        with np.errstate(all="raise"):
            np.testing.assert_allclose(lens.detail(values, neighbors, 1), values)
            neighbors[1] = .125
            self.assertTrue(np.all(lens.detail(values, neighbors, 1)[1] > .25))
            np.testing.assert_array_equal(lens.detail(values, neighbors, 0), values)
            neighbors[1, 2] = 1
            np.testing.assert_array_equal(lens.detail(values, neighbors, 1)[1], values[1])

    def test_clamped_bilinear_half_pixel(self):
        image = np.repeat(np.array([[0., 1.], [2., 3.]])[..., None], 3, axis=2)
        xy = np.array([[.5, .5], [-2, 0], [9, 12], [1, .25]])
        np.testing.assert_allclose(lens.sample(image, xy)[:, 0], [1.5, 0., 3., 1.5])

    def test_unsigned_hdr_channels(self):
        word = (15 << 6) | ((16 << 6) << 11) | ((14 << 5) << 22)
        decoded = lens.unpack(np.array([word, 0], dtype=np.uint32))
        np.testing.assert_array_equal(decoded, [[1, 2, .5], [0, 0, 0]])

    def test_grade_preserves_constant_and_clamps_indices(self):
        table = np.ones((32, 32, 32, 3))
        table[..., 0] = 0
        values = np.array([[-3., .18, 1.e9], [128., 0, .001]])
        np.testing.assert_allclose(lens.grade(values, table), [[0, 255, 255]] * 2)
