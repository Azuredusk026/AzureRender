"""Regression checks for completed-frame alignment and CPU work attribution."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest

from cpu_work_stages import summarize


def fixture(work, offset=0):
    return dict(sampleOffsetFrame=offset, completedFrames=offset+len(work),
                workStageColumns=["setup", "record"], workSamplesMs=work,
                workStagesMs=[[x/4, x*0.75] for x in work])


class WorkStagesTests(unittest.TestCase):
    def test_p95_uses_total_work_order(self):
        data = fixture([250]*300 + [8]*455 + [8.0038] + [12]*24)
        data["workStagesMs"][-1] = [12, 0]
        result = summarize(data, 300)
        self.assertEqual(result["rank"], 456)
        self.assertEqual(result["workP95Ms"], 8.0038)
        self.assertEqual(result["tailFrames"], list(range(756, 781)))
        self.assertAlmostEqual(result["tailMeanMs"]["setup"], (8.0038/4+23*3+12)/25)
        self.assertEqual(result["peakMs"]["record"], 0)

    def test_rolling_offset_and_ties(self):
        data = fixture([100]+[1]*18+[3, 3], offset=9)
        result = summarize(data, 10)
        self.assertEqual(result["samples"], 20)
        self.assertEqual(result["tailFrames"], [29, 30])
        self.assertEqual(result["peakFrame"], 30)
        self.assertEqual(summarize(data, 9)["peakFrame"], 10)
        for start in (0, 8, 30, True):
            with self.assertRaises(ValueError):
                summarize(data, start)

    def test_single_frame(self):
        self.assertEqual(summarize(fixture([0]))["tailFrames"], [1])

    def test_details_follow_parent_frame_and_rolling_offset(self):
        data = fixture([32, 12, 8], offset=9)
        data["workDetails"] = {"setup": dict(columns=["load", "other"],
                                             samplesMs=[[5, 3], [2, 1], [0, 2]])}
        result = summarize(data, 10)
        self.assertEqual(result["peakFrame"], 11)
        self.assertEqual(result.get("peakDetailsMs"), {"setup": {"load": 2, "other": 1}})

    def test_reject_details_unaligned_with_parent_including_warmup(self):
        for parent, labels, rows in (("absent", ["a"], [[1], [2]]),
                                     ("setup", ["a"], [[2]]),
                                     ("setup", ["a"], [[0], [2]]),
                                     ("setup", ["a", "a"], [[1, 0], [1, 1]]),
                                     ("setup", ["a", "b"], [[-1, 2], [1, 1]])):
            data = fixture([4, 8])
            data["workDetails"] = {parent: dict(columns=labels, samplesMs=rows)}
            with self.subTest(rows=rows), self.assertRaises(ValueError):
                summarize(data, 1)

    def test_corrupt_rows_including_warmup_are_rejected(self):
        for change in (dict(workStageColumns=["x", "x"]),
                       dict(workStagesMs=[[1, 0]]),
                       dict(workStagesMs=[[1], [1]]),
                       dict(completedFrames=3),
                       dict(workSamplesMs=[True, 1]),
                       dict(workStagesMs=[[float("nan"), 0], [1, 0]]),
                       dict(workStagesMs=[[-1, 2], [1, 0]]),
                       dict(workStagesMs=[[0, 0], [1, 0]])):
            with self.subTest(change=change), self.assertRaises(ValueError):
                summarize(fixture([1, 1]) | change, 1)


if __name__ == "__main__":
    unittest.main()
