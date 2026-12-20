"""Exercise the counter audit with captured events, including missing and misattributed data."""
import copy
from pathlib import Path
import unittest

from counter_results import DRAM, group_samples, unpack, verify

ROOT = Path(__file__).resolve().parents[2]/"evidence"
COUNTERS = ROOT/"2026-12-20-npr-counters"
REPLAY = ROOT/"2026-12-20-npr-editor/vulkan.json.gz"


class CounterChecks(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.data = unpack(COUNTERS/"counters.json.gz")
        cls.source = cls.data["attempts"][-1]["traces"][0]
        cls.trace = unpack(REPLAY)["replay"]["traces"][0]

    def test_observed_scope(self):
        result = verify(COUNTERS,REPLAY)
        self.assertEqual(len(result["attempts"]),3)
        self.assertTrue(all(result["equalAcrossReplays"][k] for k in ("main","lighting","outline","aa","compute")))
        self.assertFalse(result["equalAcrossReplays"]["preceding"])
        self.assertEqual(result["deltaMiB"],39.55078125)
        for attempt in result["attempts"]:
            for p in attempt.values():
                self.assertEqual(p["groups"]["lighting"]["PSInvocations"],1920*1080)
                self.assertEqual(p["groups"]["main"]["PSInvocations"],117061)
                self.assertFalse(any(p["byteSamples"].values()))

    def test_no_memory_estimate_from_absent_events(self):
        self.assertTrue(all(name in self.source["selected"].values() for name in DRAM))
        self.assertFalse(any(name in v for v in self.source["values"].values() for name in DRAM))
        changed = copy.deepcopy(self.source)
        changed["returned"]["dram"]=1
        with self.assertRaisesRegex(ValueError,"count"):
            group_samples(changed,self.trace)

    def test_capture_and_event_identity(self):
        for field in ("sha256","file","values"):
            changed = copy.deepcopy(self.source)
            if field=="values":
                del changed[field][str(self.trace["materials"][0]["event"])]
            else:
                changed[field] = ""
            with self.assertRaises(ValueError):
                group_samples(changed,self.trace)

    def test_missing_pipeline_reading(self):
        changed = copy.deepcopy(self.source)
        del changed["values"][str(self.trace["stages"][0]["event"])]["PSInvocations"]
        with self.assertRaisesRegex(ValueError,"sample"):
            group_samples(changed,self.trace)


if __name__=="__main__":
    unittest.main()
