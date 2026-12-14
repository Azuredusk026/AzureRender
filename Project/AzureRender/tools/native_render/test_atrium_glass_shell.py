import unittest

from native_render.atrium_glass_shell import interface_pairs


class InterfaceTests(unittest.TestCase):
    def test_pair_needs_distinct_depth_and_opposing_winding(self):
        a = [[-2, -1, 1], [2, -1, 1], [0, 2, 1]]
        b = [[x, y, 1.04] for x, y, z in a]
        self.assertEqual(interface_pairs([a, b], [0, 0, 0])["paired"], 0)
        self.assertEqual(interface_pairs([a, a[::-1]], [0, 0, 0])["paired"], 0)
        hits = interface_pairs([a, b[::-1]], [0, 0, 0])
        self.assertEqual(hits["paired"], 2)
        self.assertEqual(hits["weightedFraction"], 1)
        self.assertAlmostEqual(hits["medianPathM"], .04)
        self.assertEqual(interface_pairs([a, b[::-1]], [0, 0, 0], .03)["paired"], 0)

    def test_reject_invalid_mesh(self):
        for mesh in ([], [[[0., 0., 0.]] * 3], [[[0., float("nan"), 0.]] * 3]):
            with self.assertRaises(ValueError):
                interface_pairs(mesh, [0, 0, 0])
