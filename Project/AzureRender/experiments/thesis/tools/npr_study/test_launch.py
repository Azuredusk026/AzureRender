"""Validate transitions from actual click history without starting an editor."""
import copy
import unittest

from evidence import HERE, unpack
from launch_results import assess

ROOT = HERE.parents[1]/"evidence/2026-12-20-npr-launch"


class LaunchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.case = "check-live-2"
        cls.record = unpack(ROOT/(cls.case+".json.gz"))

    def test_complete_rehearsal(self):
        result = assess(self.record,self.case)
        self.assertEqual(result["presses"],126)
        self.assertEqual(sum(result["lighting"]),7200)
        self.assertNotIn("output",result)

    def test_click_ignored(self):
        changed = copy.deepcopy(self.record)
        changed["history"][40]["mouseDown"] = False
        with self.assertRaisesRegex(ValueError,"Click not seen"):
            assess(changed,self.case)

    def test_camera_not_reset(self):
        changed = copy.deepcopy(self.record)
        changed["history"][1189]["camera"] = changed["history"][950]["camera"]
        with self.assertRaisesRegex(ValueError,"Wrong scene camera"):
            assess(changed,self.case)

    def test_inflight_path(self):
        changed = copy.deepcopy(self.record)
        changed["live"]["retired"][856]["path"] = 1
        with self.assertRaisesRegex(ValueError,"Local read"):
            assess(changed,self.case)

    def test_transient_edit(self):
        changed = copy.deepcopy(self.record)
        changed["history"][325]["dirty"] = True
        with self.assertRaisesRegex(ValueError,"history"):
            assess(changed,self.case)

    def test_no_extra_missing_receipts(self):
        with self.assertRaisesRegex(ValueError,"receipt"):
            assess(dict(self.record,receipt=None),self.case)


if __name__=="__main__":
    unittest.main()
