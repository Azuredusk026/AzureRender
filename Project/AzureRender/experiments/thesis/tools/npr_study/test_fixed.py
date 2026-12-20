"""Checks on measured fixed-shot records. The mutation cases are never saved."""
import copy
from pathlib import Path
import unittest

import fixed_results as results
from evidence import read, unpack
from fixed_shot import orders, START, SAMPLE

ROOT = Path(__file__).resolve().parents[2]/"evidence/2026-12-20-npr-blocks"


class BlockTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.plan = read(ROOT/"plan.json")
        cls.block = unpack(ROOT/"block-01.json.gz")
        cls.spec = cls.block["spec"]
        cls.rows = [results.measure(t,cls.spec,cls.plan) for t in cls.block["trials"]]

    def test_reference_positions_and_balance(self):
        for cycle in (1,2):
            sequences = [b["sequence"] for b in orders() if b["cycle"]==cycle]
            self.assertEqual(len({tuple(s) for s in sequences}),6)
            for order in sequences:
                self.assertEqual(order[::4],[0,0])
                self.assertEqual(sorted(order[1:4]),[0,1,2])
            for position in (1,2,3):
                self.assertEqual(sorted(s[position] for s in sequences),[0,0,1,1,2,2])

    def test_measurement_bounds(self):
        trial = self.block["trials"][0]
        subset = [s["gpuMs"] for s in trial["live"]["retired"] if 305<=s["serial"]<=1304]
        self.assertEqual(len(subset),SAMPLE)
        self.assertAlmostEqual(self.rows[0]["localGpu_mean"],sum(subset)/1000,10)
        self.assertEqual(self.rows[0]["localGpu_p95"],sorted(subset)[949])

    def test_reference_exclusion(self):
        original = results.contrast(self.rows)
        alternative = copy.deepcopy(self.rows)
        alternative[0], alternative[4] = dict(alternative[4],position=1), dict(alternative[0],position=5)
        changed = results.contrast(alternative)
        self.assertEqual(changed[:3],original[:3])
        self.assertEqual(changed[3]["localGpu_delta"],-original[3]["localGpu_delta"])

    def test_duplicate_treatment(self):
        changed = copy.deepcopy(self.rows)
        changed[1]["path"] = changed[2]["path"]
        with self.assertRaises(ValueError):
            results.contrast(changed)

    def test_pose_path_and_missing_query(self):
        for key in ("seconds","outline","path","retired"):
            trial = copy.deepcopy(self.block["trials"][1])
            if key=="retired":
                trial["live"][key][START-1]["gpuMs"] = None
            else:
                trial["live"][key] = 0
            with self.assertRaises(ValueError):
                results.measure(trial,self.spec,self.plan)

    def test_wrong_frame(self):
        trial = copy.deepcopy(self.block["trials"][0])
        trial["rows"][START]["frameMs"] = trial["rows"][START-1]["frameMs"]
        with self.assertRaises(ValueError):
            results.measure(trial,self.spec,self.plan)

    def test_incomplete_round(self):
        with self.assertRaises(ValueError):
            results.distribution([row["frameGpu_mean"] for row in self.rows])

    def test_offline_archive(self):
        report = results.verify(ROOT)
        self.assertEqual(report["referenceRuns"],24)
        self.assertEqual(report["comparisons"],36)
        self.assertEqual(report["measuredFrames"],60000)
        self.assertTrue(all(len(v["localGpu"]["delta"]["cycles"])==2 for v in report["contrasts"].values()))


if __name__=="__main__":
    unittest.main()
