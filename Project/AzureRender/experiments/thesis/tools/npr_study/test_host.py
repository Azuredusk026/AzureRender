"""Exercise host timing checks with copies of real diagnostic records."""
import copy
import unittest

from evidence import HERE, read, unpack
from host_intervals import align, lower_limit, partition, review, REVIEW

ROOT = HERE.parents[1]/"evidence/2026-12-20-npr-pacing"


class HostTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.record = unpack(ROOT/"probe-1.json.gz")
        cls.identity = read(REVIEW)["identity"]

    def test_frame_join(self):
        data = self.record["data"]
        points = partition(data)
        series = data["report"]["framePacing"]["presentReturnIntervalsMs"]
        self.assertEqual([r["frame"] for r in points],[i for i,v in enumerate(series,2) if v>1000/30])
        for row in points:
            self.assertAlmostEqual(row["hostMs"],sum(row[k] for k in ("levelPoll","levelSnapshot","sceneFrame",
                                   "rendererUpdate","recordCommands","other","wait","residual")))

    def test_cpu_offset(self):
        data = copy.deepcopy(self.record["data"])
        data["report"]["cpuFrame"]["sampleOffsetFrame"] = 1
        with self.assertRaisesRegex(ValueError,"Disjoint"):
            partition(data)

    def test_accounting_error(self):
        data = copy.deepcopy(self.record["data"])
        data["report"]["cpuFrame"]["workStagesMs"][71][-1] += .1
        with self.assertRaisesRegex(ValueError,"accounting"):
            partition(data)

    def test_wrong_mode(self):
        changed = dict(self.record,case="limit-2")
        with self.assertRaisesRegex(ValueError,"Rate, mode or stage"):
            review(changed,"limit-2",self.identity)

    def test_misaligned_log(self):
        data = self.record
        with self.assertRaisesRegex(ValueError,"markers"):
            align(data["data"],data["queue"],data["markers"][1:])
        stamps = data["markers"].copy()
        stamps[0] += 100
        with self.assertRaisesRegex(ValueError,"Inconsistent"):
            align(data["data"],data["queue"],stamps)

    def test_clock_jump(self):
        sample = copy.deepcopy(self.record["queue"])
        sample["end"][1] += 5_000_000
        with self.assertRaisesRegex(ValueError,"clocks"):
            align(self.record["data"],sample,self.record["markers"])

    def test_limit_rules(self):
        results = read(ROOT/"results.json")
        cases = results["windows"]
        valid = []
        for test,ref in ((2,1),(3,4)):
            a,b = [cases["limit-"+str(i)]["observed"] for i in (test,ref)]
            valid.append(a["rateHz"]>=60 and a["p95Ms"]<=16.8 and a["p99Ms"]<b["p99Ms"] and
                         a["over33_33ms"]<=b["over33_33ms"])
        self.assertEqual(lower_limit(cases)["selected"],80 if all(valid) else 120)


if __name__=="__main__":
    unittest.main()
