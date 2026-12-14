import unittest

from native_render.atrium_motion_phase import fit_phase, with_start_times


def track(y=0., opacity=1., size=.5):
    return ([0., 1., 2.], [[x, y, 0.] for x in [0., 1., 0.]], [opacity] * 3, [size] * 3)


def box(x, y=0.):
    return [[x - .5, y - .5, -.5], [x + .5, y + .5, .5]]


class MotionPhaseTests(unittest.TestCase):
    def test_common_time_distinct_instances_visibility_and_size(self):
        value = fit_phase([track(0., 0.), track(0., size=.7), track(3.), track()],
                          [box(.4), box(.4, 3.)])
        self.assertEqual(value["nodes"], [3, 2])
        self.assertAlmostEqual(value["phase"], .4)
        self.assertAlmostEqual(value["rms"], 0.)
        self.assertAlmostEqual(value["zero"], .4)

    def test_no_reused_instance_or_invisible_match(self):
        with self.assertRaises(ValueError):
            fit_phase([track(), track(3.)], [box(.3), box(.31)])
        with self.assertRaises(ValueError):
            fit_phase([track(opacity=0.)], [box(.8)])

    def test_bad_keys_extents_and_boxes(self):
        t, p, op, half = track()
        for curve in [([0, 0, 1], p, op, half), (t, p, [0, 1], half),
                      (t, p, op, [-1, 1, 1]), (t, p[:-1], op, half)]:
            with self.assertRaises(ValueError):
                fit_phase([curve], [box(0.)])
        for boxes in [[], [box(float("nan"))], [box(0.)[::-1]]]:
            with self.assertRaises(ValueError):
                fit_phase([track()], boxes)

    def test_level_edits_are_explicit_and_preserve_locomotion(self):
        def node(name, active):
            props = dict(locomotion=active, asset="scene:/loop", state="loop")
            return dict(id=name, components={"azure.animator": dict(data=props)})
        level = dict(nodes=[node("lift", False), node("actor", True)])
        result = with_start_times(level, {"lift": .4})
        self.assertEqual(result["nodes"][1], level["nodes"][1])
        self.assertNotIn("startTime", level["nodes"][0]["components"]["azure.animator"]["data"])
        self.assertEqual(result["nodes"][0]["components"]["azure.animator"]["data"]["startTime"], .4)
        for offsets in [{}, {"actor": 3.}, {"unknown": 0.}, {"lift": -1.}, {"lift": float("nan")}]:
            with self.assertRaises(ValueError):
                with_start_times(level, offsets)
