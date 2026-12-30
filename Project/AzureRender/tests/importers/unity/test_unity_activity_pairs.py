"""Conditional prop actions inferred from C# call paths, independent of project assets."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

from unity_activity_pairs import pair, bindings


SELECT = """if (Random.Range(1, 101) <= Ratio) {
 if (!x.IsOccupied() && rack.Other()) { return rack.Extra(); }
 if (machine.Rack.Ready()) { return machine.Rack.Toggle(); }
 if ((DateTime.Now - Last).TotalMinutes >= (double)Delay) { return Pair.Random; }
}"""
HOST = """
 public bool Ready() { return cap.Due(); }
 public Arm.ActionStateType Toggle() { return cap.Next(); }
 public void Rotate() { cap.Rotate(); }
 public void Unwind() { cap.Unwind(); }
"""
CHILD = """
 public enum Position { Flat, Angled }
 private Position pose;
 public void Setup() {
   delay = UnityEngine.Random.Range(1f, 3f);
   delay = 0f;
   first = true;
 }
 public bool Due() {
   if ((DateTime.Now - used).TotalMinutes >= (double)delay) { return true; }
   return false;
 }
 public Arm.ActionStateType Next() {
   if (pose != Position.Angled) { return Arm.ActionStateType.Turn; }
   return Arm.ActionStateType.Return;
 }
 public void Rotate() { Signal(Step.Spin); pose = Position.Angled; Defer(); }
 public void Unwind() { Signal(Step.Reverse); pose = Position.Flat; Defer(); }
 private void Defer() {
   if (first) { delay = Random.Range(1.25f, 3f); first = false; }
   else { delay = UnityEngine.Random.Range(4f, 8f); }
   used = DateTime.Now;
 }
"""
RULE = {"via": "cap", "enum": "Step", "dispatch": "Signal"}
BOUND = {"Turn": ("Rotate", 41), "Return": ("Unwind", 28)}


def resolve(key):
    marker, clip = BOUND[key]
    return {"value": clip, "duration": 6, "timeout": 10}, [{"name": marker, "seconds": .35}]


class TimedPairTest(unittest.TestCase):
    def test_follow_forwarders_and_the_final_reset(self):
        bound, = bindings(SELECT, HOST, [RULE])
        self.assertEqual(bound, (RULE, "Due", "Next"))
        item = pair(CHILD, *bound, resolve)
        self.assertEqual(item["first"], [75, 180])
        self.assertEqual(item["repeat"], [240, 480])
        self.assertEqual(item["initial"], 1)
        self.assertEqual([(x["event"], x["value"]) for x in item["actions"]], [("Rotate", 41), ("Unwind", 28)])
        self.assertEqual(pair(CHILD.replace("Flat, Angled", "Angled, Flat"), *bound, resolve)["initial"], 2)

    def test_unrelated_conditions_cannot_select_actions(self):
        self.assertFalse(bindings(SELECT, HOST, []))
        self.assertFalse(bindings(SELECT.replace("Random.Range", "RandomXRange"), HOST, [RULE]))
        self.assertFalse(bindings(SELECT.replace("if (machine", "} if (machine"), HOST, [RULE]))
        self.assertFalse(bindings(SELECT.replace("machine.Rack.Toggle", "second.Toggle"), HOST, [RULE]))
        self.assertFalse(bindings(SELECT, HOST.replace("return cap.Next", "return lid.Next"), [RULE]))
        self.assertFalse(bindings(SELECT, HOST, [dict(RULE, via="cover")]))
        self.assertFalse(bindings("if (machine.Rack.Ready()) { return machine.Rack.Toggle(); }", HOST, [RULE]))

    def test_mismatched_selector_event_and_time_anchors_are_rejected(self):
        for bad in (CHILD.replace("pose = Position.Flat", "pose = Position.Angled"),
                    CHILD.replace("1.25f", "5f"), CHILD.replace("used =", "other ="),
                    CHILD.replace("delay = 0f;", ""), CHILD.replace("first = true", "once = true"),
                    CHILD.replace("Position pose;", "Position pose = Position.Angled;")):
            with self.subTest(script=bad), self.assertRaises(ValueError):
                pair(bad, RULE, "Due", "Next", resolve)
        def alias(key):
            action, markers = resolve(key)
            return dict(action, value=5), markers

        with self.assertRaises(ValueError):
            pair(CHILD, RULE, "Due", "Next", alias)
        for events in ([], [{"name": "Rotate", "seconds": 8}], [{"name": "Rotate", "seconds": .2}] * 2):
            with self.subTest(markers=events), self.assertRaises(ValueError):
                pair(CHILD, RULE, "Due", "Next", lambda key: (resolve(key)[0], events))

POSE = """
 public void Restore() {
   switch (pose) {
     case Position.Flat: drive.Play("Fold", 0, 1f); break;
     case Position.Angled: drive.Play("Lift", 0, 1f); break;
   }
 }
"""
START = dict(RULE, controllers=["drive"], initialPose={"method": "Restore", "state": "Angled"})


class InitialPoseTest(unittest.TestCase):
    def test_selects_play_target_and_next_motion_from_the_same_enum(self):
        item = pair(CHILD + POSE, START, "Due", "Next", resolve)
        self.assertEqual(item["initial"], 2)
        self.assertEqual(item["pose"], {"event": "Rotate", "clipState": "Lift", "state": "Angled", "method": "Restore"})
        other = dict(START, initialPose={"method": "Restore", "state": "Flat"})
        folded = pair(CHILD + POSE, other, "Due", "Next", resolve)
        self.assertEqual(folded["initial"], 1)
        self.assertEqual((folded["pose"]["event"], folded["pose"]["clipState"]), ("Unwind", "Fold"))
        self.assertNotIn("pose", pair(CHILD + POSE, RULE, "Due", "Next", resolve))

    def test_refuses_unbound_ambiguous_or_unrelated_poses(self):
        for bad in ("", POSE.replace("drive.", "other."), POSE.replace("switch (pose)", "switch (mode)"),
                    POSE.replace("Flat", "Angled"), POSE.replace("1f", "0.5f"), POSE.replace("Fold", "Lift"),
                    POSE.replace("break;", "Clear(); break;"), POSE.replace("0, 1f", "2, 1f")):
            with self.subTest(code=bad), self.assertRaises(ValueError):
                pair(CHILD + bad, START, "Due", "Next", resolve)
        for cfg in ({}, {"method": "Restore", "state": "Bent"}, dict(START["initialPose"], seconds=4)):
            with self.subTest(config=cfg), self.assertRaises(ValueError):
                pair(CHILD + POSE, dict(START, initialPose=cfg), "Due", "Next", resolve)
