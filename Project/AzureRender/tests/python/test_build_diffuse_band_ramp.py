import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest

from cli.assets.build_diffuse_band_ramp import make_ramp


class DiffuseBandsTests(unittest.TestCase):
    def test_texel_centers_and_shadow_scale(self):
        image, scale = make_ramp([.375, .625], [[0,0,0], [.5,.5,.5], [1,1,1]], 4)
        self.assertEqual(scale, 0)
        self.assertEqual([image.getpixel((i, 0)) for i in range(4)],
                         [(0,0,0,0), (55,55,55,55), (255,255,255,255), (255,255,255,255)])

    def test_soft_transition_at_clipped_edges(self):
        image, _ = make_ramp([.25], [[0,0,0], [1,1,1]], 4, widths=[1])
        self.assertEqual(image.getpixel((1, 0)), (128,128,128,128))
        self.assertEqual(image.getpixel((3, 0)), (255,255,255,255))
        with self.assertRaises(ValueError):
            make_ramp([.25], [[0,0,0], [1,1,1]], 4, widths=[])

    def test_white_control_and_invalid_thresholds(self):
        image, scale = make_ramp([], [[1,1,1]], 1)
        self.assertAlmostEqual(scale, 1)
        self.assertEqual(image.getpixel((0, 0)), (255,255,255,255))
        with self.assertRaises(ValueError):
            make_ramp([.8,.2], [[0,0,0]] * 3, 8)


if __name__ == '__main__':
    unittest.main()
