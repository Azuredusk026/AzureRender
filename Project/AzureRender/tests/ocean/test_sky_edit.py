"""Check the edit lists and the source-backed dissolve test."""

import unittest

import numpy as np

from check_sky_edit import DISSOLVE, FRAMES, check_fade, inspect, timeline
from check_dusk_stability import failures, motion_summary, shore_flow, turn_degrees


class SkyEditTests(unittest.TestCase):
    def test_simultaneous_directions_and_dry_beach(self):
        dry = (0, 0, 0., 0., 0.)
        east = (5, 5, 1., 5., 0.)
        west = (5, 0, -1., -5., 0.)
        south = (5, 5, 1., 0., 5.)
        outer = [east] * 5
        inlet = motion_summary([east, west, east, east, south], outer)
        self.assertEqual((inlet["comparedPairs"], inlet["over45"], inlet["over90"]), (5, 2, 1))
        # A mean direction alone misses the opposite and perpendicular samples.
        self.assertLess(inlet["bearing"], 45.)
        self.assertEqual(inlet["positivePairs"], 4)
        wash = motion_summary([dry, dry, west, west, dry], outer)
        self.assertEqual((wash["pairs"], wash["movingPairs"], wash["over90"]), (5, 2, 2))
        self.assertEqual(wash["median"], -1.)
        flows = dict(outer=motion_summary(outer, outer), inlet=inlet, wash=wash)
        self.assertEqual(list(failures(flows)), [])
        flows["wash"] = motion_summary([dry] * 5, outer)
        self.assertEqual(flows["wash"]["comparedPairs"], 0)
        self.assertEqual(list(failures(flows)), [])

    def test_local_motion_and_dusk(self):
        flow = {"inner": {"landward": .71, "median": .42, "bearing": 53.},
                "outer": {"landward": .62, "median": .26, "bearing": 29.}}
        sky = dict(corePeak=8., haloPeak=3., rowPeak=.5, starCount=90, starMax=6,
                   colors=[dict(rgb=[[20., 32., 54.]] * 3 + [[70., 60., 50.]])])
        self.assertEqual(list(failures(flow, sky)), [])
        # Both patches can pass the normal projection test even when the
        # outer texture travels right and the inner texture comes at us.
        split = {name: dict(flow[name], bearing=angle)
                 for name, angle in (("outer", 0.), ("inner", 90.))}
        self.assertEqual(turn_degrees(split), 90.)
        self.assertEqual(list(failures(split, sky)), ["Disjoint coast motion"])
        split["outer"]["bearing"], split["inner"]["bearing"] = -179., 176.
        self.assertEqual(turn_degrees(split), 5.)
        inlet = dict(flow, inlet=dict(flow["inner"], bearing=83.))
        self.assertEqual(turn_degrees(inlet), 54.)
        self.assertEqual(list(failures(inlet, sky)), ["Disjoint coast motion"])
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

    def test_offshore_cut(self):
        self.assertEqual(list(timeline("sea")), [
            ("dawn", 0, 248), ("beams", 231, 518), ("buoy", 501, 758), ("sunset", 741, 1079)])
        with self.assertRaisesRegex(ValueError, "one clip per shot"):
            inspect("unused.mp4", "sea", ["first.mp4"] * 5)
        with self.assertRaisesRegex(ValueError, "Incomplete coast"):
            shore_flow([])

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
