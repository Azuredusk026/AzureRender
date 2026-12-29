import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import struct
import unittest

import numpy as np
from crop_view_fog import crop_view


class CropFogTests(unittest.TestCase):
    def setUp(self):
        self.binding = {"asset": "assets:/original.azfog", "captureView": {
            "projection": "perspective", "projectionOffset": [0, 0]},
            "projection": {"extent": [400, 200], "pixelCenterOffset": .5, "jitterRadius": 0}}
        self.samples = np.zeros((2, 1, 4, 4), dtype="<f2")
        self.samples[..., 0] = [0, 1, 2, 3]
        self.samples[1, ..., 1] = 2
        self.samples[..., 3] = [1, .75, .5, .25]
        self.volume = struct.pack("<8s3I", b"AZFOG001", 4, 1, 2) + self.samples.tobytes()

    def test_centered_crop_preserves_vertical_and_depth_coordinates(self):
        original = copy.deepcopy(self.binding)
        data, binding = crop_view(self.volume, self.binding, [200, 200], "assets:/crop.azfog")
        result = np.frombuffer(data, "<f2", offset=20).reshape(self.samples.shape)
        np.testing.assert_array_equal(result[0, 0, :, 0], [.75, 1.25, 1.75, 2.25])
        np.testing.assert_array_equal(result[1, 0, :, 1], [2]*4)
        np.testing.assert_array_equal(result[0, 0, :, 3], [0.8125, 0.6875, 0.5625, 0.4375])
        self.assertEqual(self.binding, original)
        self.assertEqual(binding["projection"]["extent"], [200, 200])
        self.assertEqual(binding["asset"], "assets:/crop.azfog")

    def test_same_aspect_is_exact_and_wider_views_need_more_rays(self):
        self.assertEqual(crop_view(self.volume, self.binding, [800, 400], "assets:/copy.azfog")[0], self.volume)
        for size in ([401, 200], [0, 10], [True, 10]):
            with self.assertRaises(ValueError):
                crop_view(self.volume, self.binding, size, "assets:/crop.azfog")
        self.binding["projection"]["jitterRadius"] = 1
        with self.assertRaises(ValueError):
            crop_view(self.volume, self.binding, [300, 200], "assets:/crop.azfog")


if __name__ == "__main__":
    unittest.main()
