"""Check the six-launch schedule and period analysis with measured inputs only."""
import copy
from itertools import permutations
from pathlib import Path
import unittest

from evidence import read, unpack
from switch_results import compare, design, segments, summarize

ROOT = Path(__file__).resolve().parents[2]/"evidence/2026-12-20-npr-switches"


class SwitchTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.spec = read(ROOT/"plan.json")
        cls.first = unpack(ROOT/"switch-01.json.gz")
        cls.rows = segments(cls.first,1,cls.spec)

    def test_positions_and_directed_neighbours(self):
        labels = {"STTS","TSST","DTTD","TDDT","DSSD","SDDS"}
        order = design()
        self.assertEqual(self.spec["launches"],order)
        for groups in order+list(zip(*order,strict=True)):
            self.assertEqual(set(groups),labels)
        self.assertCountEqual([p for launch in order for p in zip(launch,launch[1:])],permutations(labels,2))

    def test_serial_boundaries(self):
        data = self.first["live"]["retired"]
        self.assertEqual((self.rows[0]["first"],self.rows[-1]["last"]),(401,8000))
        for i,r in enumerate(self.rows):
            samples = [s for s in data if 401+320*i<=s["serial"]<=640+320*i]
            self.assertEqual(len(samples),240)
            self.assertAlmostEqual(r["localGpuMs"],sum(s["gpuMs"] for s in samples)/240)
            self.assertAlmostEqual(r["cpuUs"],sum(s["recordingMs"] for s in samples)*1000/240)

    def test_host_window(self):
        pacing = self.first["report"]["framePacing"]
        host = dict(zip(pacing["presentReturnFrames"],pacing["presentReturnIntervalsMs"],strict=True))
        for r in self.rows:
            self.assertEqual(r["hostPeakMs"],max(v for k,v in host.items() if -2<=k-r["command"]<=4))
        self.assertFalse(self.rows[0]["changed"])
        self.assertTrue(self.rows[1]["changed"])
        self.assertFalse(self.rows[2]["changed"])

    def test_signed_pairs_and_repeat(self):
        for pair in compare(1,self.rows):
            x,y = pair["contrast"].split("/")
            group = [r for r in self.rows if set(r["sequence"])=={x,y}]
            self.assertEqual(len(group),8)
            a,b = (sum(r["frameGpuMs"] for r in group if r["path"]==p)/4 for p in (x,y))
            self.assertAlmostEqual(pair["frameGpuMs_delta"],a-b)
            self.assertAlmostEqual(pair["frameGpuMs_percent"],100*(a/b-1))
            for label in ("ABBA","BAAB"):
                selected = [r for r in group if r["sequence"]==pair[label]]
                self.assertEqual(pair[f"cpuUs_{label}Repeat"],selected[2]["cpuUs"]-selected[1]["cpuUs"])

    def test_drop_or_permute(self):
        with self.assertRaises(ValueError):
            compare(1,self.rows[1:])
        with self.assertRaises(ValueError):
            compare(1,self.rows[::-1])
        with self.assertRaises(ValueError):
            summarize(self.rows,compare(1,self.rows))

    def test_missing_query_in_adaptation(self):
        changed = copy.deepcopy(self.first)
        changed["live"]["retired"][330]["gpuMs"] = None
        with self.assertRaisesRegex(ValueError,"Incomplete local timings"):
            segments(changed,1,self.spec)

    def test_wrong_inflight_path(self):
        changed = copy.deepcopy(self.first)
        changed["live"]["retired"][640]["path"] = 0
        with self.assertRaisesRegex(ValueError,"Wrong in-flight query label"):
            segments(changed,1,self.spec)

    def test_altered_source_csv(self):
        changed = copy.deepcopy(self.first)
        changed["rows"][12]["shadowMs"] += "0"
        with self.assertRaisesRegex(ValueError,"CSV checksum"):
            segments(changed,1,self.spec)


if __name__=="__main__":
    unittest.main()
