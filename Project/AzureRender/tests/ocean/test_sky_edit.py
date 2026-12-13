"""Check the two edit lists and the source-backed dissolve test."""

import unittest

import numpy as np

from check_sky_edit import DISSOLVE, FRAMES, check_fade, inspect, timeline


class SkyEditTests(unittest.TestCase):
    def test_layouts(self):
        for layout, starts in (("nine", list(range(0, 1265, 158))),
                               ("five", [0, 231, 501, 741, 1101])):
            with self.subTest(layout=layout):
                shots = list(timeline(layout))
                self.assertEqual([start for _, start, _ in shots], starts)
                self.assertEqual(shots[-1][2], FRAMES - 1)
                self.assertEqual(FRAMES, 1440)
                for previous, current in zip(shots, shots[1:]):
                    self.assertEqual(previous[2] + 1 - current[1], 18)

    def test_wrong_clip_count(self):
        with self.assertRaisesRegex(ValueError, "one clip per shot"):
            inspect("unused.mp4", "five", ["first.mp4"])

    def test_dissolve_and_hard_cut(self):
        a = np.zeros((DISSOLVE, 2, 2, 3), dtype=np.float32)
        b = a + 180
        mix = a + 10 * np.arange(18)[:, None, None, None]
        self.assertLess(check_fade(a, b, mix), .01)
        with self.assertRaisesRegex(ValueError, "Dissolve mismatch"):
            check_fade(a, b, np.where(mix < 90, a, b))
        with self.assertRaisesRegex(ValueError, "Dissolve mismatch"):
            check_fade(a, b, mix + 10)


if __name__ == "__main__":
    unittest.main()
