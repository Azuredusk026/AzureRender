"""间隔图覆盖所有相邻帧，保留孤立长帧。"""
import unittest
from xml.etree import ElementTree

from evidence import HERE, read, unpack
from rehearsal_figure import blocks, lane


class IntervalFigureTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        base = HERE.parents[1]/"evidence/2026-12-20-npr-cursor"
        cls.data = unpack(base/"launch-live.json.gz")
        cls.result = read(base/"launch.json")["launch-live"]

    def test_maximum(self):
        values = blocks(self.data)
        self.assertEqual(len(values),600)
        self.assertEqual(max(p for _,p in values),self.result["host"]["maxMs"])
        self.assertTrue(all(2<=m<=peak for m,peak in values))

    def test_missing_first_pair(self):
        timing = self.data["report"]["framePacing"]
        broken = dict(timing,presentReturnFrames=timing["presentReturnFrames"][1:])
        with self.assertRaisesRegex(ValueError,"adjacent pair"):
            blocks(dict(report=dict(framePacing=broken)))

    def test_switch_marks(self):
        stats = dict(self.result,monitor=dict(complete=True,isolated=False))
        rows = lane(self.data,stats,"普通运行",0,11)
        group = ElementTree.fromstring("<g>"+"".join(rows)+"</g>")
        self.assertEqual(len(group.findall("path[@stroke='#734c9f']")),18)
        self.assertIn("有并发",group.find("text").text)


if __name__=="__main__":
    unittest.main()
