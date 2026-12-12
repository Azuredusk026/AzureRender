import math
import unittest
from unittest.mock import patch
from copy import deepcopy

from courier import check_sequence
from source_rotation import confirm_peak
from audit import check_sources, compare, measure, schedule, settled, velocity


def turn(degrees):
    angle = math.radians(degrees) / 2
    return [0, 0, math.sin(angle), math.cos(angle)]


class ContinuityTests(unittest.TestCase):
    def test_sign_flip_and_short_arc_across_half_turn(self):
        self.assertEqual(velocity(turn(0), [-x for x in turn(0)], 0.2), (0, 0, 0))
        self.assertAlmostEqual(velocity(turn(179), turn(-179), 0.1)[2], 20)
        self.assertAlmostEqual(velocity(turn(-179), turn(179), 0.1)[2], -20)

    def test_noncommuting_rotations_in_parent_frame(self):
        # A local X quarter-turn followed by a parent Y quarter-turn.
        result = velocity([math.sqrt(.5), 0, 0, math.sqrt(.5)], [.5, .5, -.5, .5], .5)
        for observed, expected in zip(result, (0, 180, 0), strict=True):
            self.assertAlmostEqual(observed, expected)

    def test_invalid_inputs(self):
        for q, dt in ((turn(0), 0), (turn(0), -1), ([1, 0], 1),
                      ([0, 0, 0, 0], 1), ([math.nan] * 4, 1)):
            with self.assertRaises(ValueError):
                velocity(turn(0), q, dt)

    def setUp(self):
        self.data = dict(version=1, seconds=.4, events=[[.2, "start", "b"]],
                         bones=[dict(name="pivot")], graph=dict(initial="a",
                         states=[dict(name="a", clip=0), dict(name="b", clip=1)],
                         transitions=[{"from": "a", "to": "b", "blendSeconds": .2}]))
        self.rows = []
        for i, angle in enumerate((0, 10, 0, -10, -10)):
            t = i / 10 if i < 2 else (i - 1) / 10
            self.rows.append(dict(frame=i, time=t, state="a" if i < 2 else "b",
                                  samples=[dict(clip=int(i >= 2), seconds=t, weight=1)],
                                  local=dict(pivot=turn(angle)), root=[0, 0, 0]))

    def test_velocity_reversal_with_equal_magnitude(self):
        event = measure(self.data, 10, self.rows)["windows"][0]
        self.assertAlmostEqual(event["peak"], 100)
        self.assertAlmostEqual(event["entryDelta"], 200)

    def test_reject_bad_time_missing_joint_or_bad_weights(self):
        for key, value in (("state", "b"), ("frame", 0), ("time", 0), ("local", {}),
                           ("root", [0, 0, math.inf]), ("samples", [])):
            damaged = deepcopy(self.rows)
            damaged[1][key] = value
            with self.assertRaises(ValueError):
                measure(self.data, 10, damaged)
        with self.assertRaises(ValueError):
            measure(self.data, 10, self.rows[:-1])

    def test_outgoing_clock_keeps_phase(self):
        with self.assertRaises(ValueError):
            check_sources(self.data, 10, self.rows)
        samples = self.rows[2]["samples"]
        samples.insert(0, dict(clip=0, weight=.5, seconds=.2))
        samples[1]["weight"] = .5
        check_sources(self.data, 10, self.rows)
        samples[0]["seconds"] = .1
        with self.assertRaises(ValueError):
            check_sources(self.data, 10, self.rows)

    def test_settled_pose_must_match(self):
        trial = deepcopy(self.rows)
        trial[2]["local"]["pivot"] = turn(45)
        settled(self.data, 10, self.rows, trial)
        trial[3]["local"]["pivot"] = turn(45)
        with self.assertRaises(ValueError):
            settled(self.data, 10, self.rows, trial)

    def test_ambiguous_inputs(self):
        for t in (.1, .2, .25, .4):
            self.data["events"] = [[.2, "start", "b"], [t, "stop", "a"]]
            with self.assertRaises(ValueError):
                schedule(self.data, 10)

    @patch("source_rotation.rotation_keys", return_value=([0., .2], [turn(0), turn(90)]))
    def test_fast_motion_requires_matching_keys_and_clock(self, _keys):
        document = dict(model="fixture", joints={"pivot": "root/pivot"})
        window = dict(peakFrame=1, joint="pivot")
        rows = [dict(local={"pivot": turn(a)}, samples=[dict(clip=0, seconds=t, weight=1)])
                for t, a in ((0., 0), (.1, 45))]
        proof = confirm_peak(document, rows, 10, window)
        self.assertAlmostEqual(proof["degreesPerSecond"], 450)
        for field, value in (("clip", 1), ("seconds", .18), ("weight", .5)):
            trial = deepcopy(rows)
            trial[1]["samples"][0][field] = value
            self.assertIsNone(confirm_peak(document, trial, 10, window))
        rows[1]["local"]["pivot"] = turn(70)
        self.assertIsNone(confirm_peak(document, rows, 10, window))

    def test_equal_time_events_preserve_order_and_multiplicity(self):
        case = dict(patches=[], states=[[0, "land"]], markers={"land": [[0, "step"], [0, "dust"]]},
                    expected=["step", "dust"])
        events = [[name, "land", i, 0, i, 0, name, True, "{}", 0, "land", 0, 0, 1]
                  for i, name in enumerate(case["expected"])]
        row = dict(frame=0, state="land", events=events)
        check_sequence(case, 60, [row])
        for damaged in (events[::-1], events[:1], events + events):
            with self.assertRaises(ValueError):
                check_sequence(case, 60, [dict(row, events=damaged)])

    def test_frame_rate_scaling(self):
        def rates(power):
            return [dict(fps=f, windows=[dict(frame=f, trigger="start", peak=f**power)])
                    for f in (30, 60, 120)]
        self.assertFalse(compare(rates(1), rates(0)))
        self.assertTrue(compare(rates(1), rates(1)))
        self.assertTrue(compare(rates(0), rates(0)))


if __name__ == "__main__":
    unittest.main()
