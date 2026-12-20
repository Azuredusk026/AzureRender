"""Offline rejection cases for the matched desktop replays."""
import copy
import unittest

from audit import read
from display_replay import evaluate, verify_plan
from evidence import HERE, unpack

ROOT = HERE.parents[1]/"evidence/2026-12-20-npr-display"


class DisplayTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.plan = read(ROOT/"plan.json")
        cls.case = "event-1"
        cls.data = unpack(ROOT/(cls.case+".json.gz"))

    def test_complete(self):
        verify_plan(self.plan)
        result = evaluate(self.plan,self.case,self.data)
        self.assertEqual(result["presses"],126)
        self.assertEqual(result["host"]["count"],7199)
        self.assertGreaterEqual(result["host"]["over33_33ms"],result["over100ms"])

    def test_editor_swap(self):
        with self.assertRaisesRegex(ValueError,"identity"):
            evaluate(self.plan,"poll-1",dict(self.data,case="poll-1"))

    def test_reordered(self):
        with self.assertRaisesRegex(ValueError,"procedure"):
            verify_plan(dict(self.plan,order=sorted(self.plan["order"])))

    def test_setting_change(self):
        bad = copy.deepcopy(self.plan)
        bad["event"]["levels"]["03-paths.azurelevel"]="unknown"
        with self.assertRaisesRegex(ValueError,"scene or setting"):
            verify_plan(bad)

    def test_no_scaled_replacement(self):
        with self.assertRaisesRegex(ValueError,"Comparison scale"):
            evaluate(self.plan,self.case,dict(self.data,dpi=1.25))

    def test_launcher_must_be_checked_separately(self):
        new = dict(self.data,receipt=dict(self.data["receipt"],entry="launcher"))
        with self.assertRaisesRegex(ValueError,"Invocation"):
            evaluate(self.plan,self.case,new)

    def test_start_time(self):
        new = dict(self.data,receipt=dict(self.data["receipt"],startedUtc=self.plan["createdUtc"]))
        with self.assertRaisesRegex(ValueError,"Invocation"):
            evaluate(self.plan,self.case,new)


if __name__=="__main__":
    unittest.main()
