"""Verify the still comparison with small independent inputs."""
import unittest
from unittest.mock import patch

import numpy as np
from PIL import Image

from native_render.atrium_static_compare import compare, load_rgb


class RegisteredStillTests(unittest.TestCase):
    def setUp(self):
        self.a = np.full((15, 16, 3), 128, dtype=np.uint8)
        self.region = {"left": [0, 0, 11, 15]}

    def test_alpha_is_not_coverage(self):
        with patch.object(Image, "open", return_value=Image.new("RGBA", (16, 15), (128, 128, 128, 0))):
            np.testing.assert_array_equal(load_rgb("buffer"), self.a)

    def test_exclusive_bound_and_linear_light(self):
        b = self.a.copy()
        b[:, 11:] = 0
        result = compare(self.a, b, self.region)["left"]
        self.assertAlmostEqual(result["ssim"], 1)
        self.assertAlmostEqual(result["referenceMedianLinear"], .2158605)
        self.assertEqual(result["relativeError"], 0)
        self.assertEqual(result["rgbMAE"], 0)
        self.assertIsNone(compare(self.a * 0, self.a, self.region)["left"]["relativeError"])

    def test_reject_invalid_regions_and_unmatched_sizes(self):
        for bounds in [[-1, 0, 15, 15], [0, 0, 17, 15], [0, 0, 10, 15], [0., 0, 11, 15]]:
            with self.subTest(bounds=bounds), self.assertRaises(ValueError):
                compare(self.a, self.a, {"bad": bounds})
        with self.assertRaises(ValueError):
            compare(self.a, self.a[1:], self.region)


if __name__ == "__main__":
    unittest.main()
