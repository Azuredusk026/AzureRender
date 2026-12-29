import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest
from unittest.mock import patch

import numpy as np

from measure_texture_directionality import measure, scan


class TextureDirectionality(unittest.TestCase):
    def test_stripes_and_rotation(self):
        stripes = np.tile(np.repeat([80, 230], 8), (64, 8)).astype(np.uint8)
        for image in (stripes, stripes.T):
            result = measure(image)
            self.assertEqual((result["tiles"], result["aligned"]), (2, 2))
            self.assertAlmostEqual(result["mean"], 1.0, places=5)

    def test_isotropic_regions(self):
        y, x = np.indices((128, 128))
        squares = np.where((x // 8 + y // 8) % 2, 255, 65).astype(np.uint8)
        result = measure(squares)
        self.assertEqual((result["tiles"], result["aligned"]), (4, 0))

    def test_empty_and_partial_regions(self):
        uniform = np.full((64, 64), 220, dtype=np.uint8)
        self.assertIsNone(measure(uniform)["mean"])
        with self.assertRaises(ValueError):
            measure(uniform[:-1])
        with self.assertRaises(ValueError):
            measure(uniform, 0)

    @patch("measure_texture_directionality.cv2.VideoCapture")
    def test_incomplete_stream_is_rejected(self, capture):
        capture.return_value.read.return_value = (False, None)
        with self.assertRaisesRegex(ValueError, "Missing frame"):
            scan("short", (0, 0, 64, 64), 10, 64)
        capture.return_value.release.assert_called_once()
