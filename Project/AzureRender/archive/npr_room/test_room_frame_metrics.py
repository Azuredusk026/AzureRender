import unittest

import numpy as np

from tools.npr_room.room_frame_metrics import frame_metrics, sampled_surface_gain
from tools.npr_room.room_source_surfaces import scene_bands


class RoomFrameMetricTests(unittest.TestCase):
    def test_identical_frames_and_spatial_error(self):
        rgb = np.zeros((22, 22, 3), dtype=np.uint8)
        rgb[:, :11] = 200
        identical = frame_metrics(rgb, rgb)
        self.assertAlmostEqual(identical["ssim"], 1)
        self.assertEqual(identical["sampleLuma"], 100)
        shifted = frame_metrics(rgb, np.roll(rgb, 1, axis=1))
        self.assertLess(shifted["ssim"], 1)
        self.assertEqual(shifted["sampleLuma"], identical["sampleLuma"])
        self.assertGreater(shifted["lumaMAE"], 0)
        with self.assertRaises(ValueError):
            frame_metrics(rgb[:10], rgb[:10])

    def test_lighting_limits_and_forward_light_weight(self):
        authored = {"_LightMinLimit": .05, "_LightMaxLimit": .8, "_AsUnlit": .15}
        self.assertEqual(scene_bands(authored), {"schemaVersion": 1, "minimum": .05,
                         "maximum": .8, "unlitMix": .15, "additionalWeight": .85})
        with self.assertRaises(ValueError):
            scene_bands(authored | {"_LightMaxLimit": 0})

    def test_surface_gain_preserves_unbiased_channels(self):
        rendered = np.full((12, 12, 3), 160, dtype=np.uint8)
        target = rendered.copy()
        target[..., 1] = 100
        red, green, blue = sampled_surface_gain([(target, rendered)])
        self.assertEqual((red, blue), (1, 1))
        self.assertTrue(.3 < green < .5)
