"""Only observed graph edges may account for a story cue outside its entry state."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
from timeline_evidence import TransitionAudit, restorations


class TimelineTests(unittest.TestCase):
    def setUp(self):
        states = [dict(name=k, clip=v) for k, v in zip("abcdef", [0, 0, 1, 2, 3, 4])]
        timeline = [dict(**{"from": k, "to": v}, afterSeconds=2.) for k, v in ("ac", "cd", "ec", "fe")]
        leave = {"from": "d", "to": "e", "conditions": [dict(parameter="body", op="!=", value=9)]}
        self.audit = TransitionAudit(dict(states=states, timeline=timeline, transitions=[leave]), "body")

    def test_only_measured_timing_and_state_links(self):
        kind = self.audit.reason
        self.assertEqual(kind("a", "b", 9, ["b"], 0), "sameClip")
        self.assertEqual(kind("a", "d", 9, ["c", "d"], 3.), "continuation")
        self.assertEqual(kind("c", "e", 9, ["f", "e"], 1.9), "interrupted")
        self.assertEqual(kind("a", "c", 7, ["d", "e", "c"], 4.), "conditionalExit")
        for args in (("a","e",9,["d","e"],1.), ("a","c",7,["f","c"],1.),
                     ("c","e",9,["e"],2.1), ("a","b",1,["c"],1.)):
            with self.assertRaises(ValueError):
                kind(*args)

    def test_restore_same_activity_and_verify_exact_parameter_and_native_state(self):
        first = dict(state="listen", value=3)
        second = dict(state="lean", value=4)
        other = dict(state="drink", value=7)
        actor = dict(phases=dict(rest=first), cycle=dict(rest=["sound", "tea"], rows={
            "sound": dict(base=first, alternative=second), "tea": dict(base=other)}))
        pairs = [[3, 4, "lean"], [7, 7, "drink"], [4, 4, "lean"]]
        self.assertEqual(restorations(actor, 3, pairs), {"sound": 2, "tea": 1})
        for pair in ([], [[7, 3, "listen"]], [[4, 4, "listen"]], [[9, 3, "listen"]]):
            with self.subTest(pair=pair), self.assertRaises(ValueError):
                restorations(actor, 1, pair)
