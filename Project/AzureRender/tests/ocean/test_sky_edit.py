"""Check the two edit lists and the source-backed dissolve test."""

import unittest

import numpy as np

from check_sky_edit import DISSOLVE, FRAMES, check_fade, inspect, timeline
from check_dusk_stability import failures


class SkyEditTests(unittest.TestCase):
    def test_local_motion_and_dusk(self):
        flow = {"inner": {"landward": .71, "median": .42},
                "outer": {"landward": .62, "median": .26}}
        sky = dict(corePeak=8., haloPeak=3., rowPeak=.5, starCount=90, starMax=6,
                   colors=[dict(rgb=[[20., 32., 54.]] * 3 + [[70., 60., 50.]])])
        self.assertEqual(list(failures(flow, sky)), [])
        for key, value in (("corePeak", 47.), ("haloPeak", 7.79), ("rowPeak", 1.7),
                           ("starCount", 0), ("starMax", 26),
                           ("colors", [dict(rgb=[[24., 18., 39.]] * 4)])):
            with self.subTest(key=key):
                self.assertEqual(len(list(failures(flow, {**sky, key: value}))), 1)
        for key, value in (("landward", .45), ("median", -.19)):
            with self.subTest(key=key):
                reverse = {**flow, "outer": {**flow["outer"], key: value}}
                self.assertEqual(list(failures(reverse, sky)), ["Reverse motion in outer"])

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
