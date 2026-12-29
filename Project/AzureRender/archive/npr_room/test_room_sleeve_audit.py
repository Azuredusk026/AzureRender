"""Paired Player trace checks for sleeve deformation."""
import unittest
from copy import deepcopy

from tools.npr_room.verify_room_sleeve import regressions


class SleeveAuditTest(unittest.TestCase):
    def setUp(self):
        self.base = dict(clip=3, samples=2, faces=9, panelEdges=12, panelFrames=2,
                         seamCopies=3, opposedNormals=4, meanAbsStrain=.2, maxAbsStrain=.5,
                         maxStep=.02, maxSecondDifference=.01, maxSeamGap=0., maxActive=2,
                         targets=3, layerPairs=dict(body=60, top=30), selfPairs=[40, 20],
                         frames=[dict(seconds=.1, frame=20), dict(seconds=.2, frame=21)],
                         maxPositionError=1.e-7, chairPairs=0, inversions=[6, 0])
        self.current = deepcopy(self.base)

    def test_clip_time_is_independent_of_startup(self):
        for row in self.current["frames"]:
            row["frame"] += 17
        self.current["layerPairs"]["body"] -= 8
        self.assertEqual(regressions(self.base, self.current), {})

    def test_clearance_does_not_offset_other_regressions(self):
        self.current["layerPairs"].update(body=25, top=31)
        self.current.update(selfPairs=[40, 21], maxStep=.022, opposedNormals=5)
        self.assertEqual(regressions(self.base, self.current),
                         dict(selfPairs=(20, 21), maxStep=(.02, .022),
                              opposedNormals=(4, 5), top=(30, 31)))

    def test_rejects_unrelated_or_incomplete_traces(self):
        for change in (dict(clip=1), dict(frames=[]), dict(layerPairs={}),
                       dict(frames=[dict(seconds=.1), dict(seconds=.3)]),
                       dict(frames=[dict(seconds=.1)]*2), dict(panelEdges=8),
                       dict(maxStep=float("nan")), dict(inversions=[6, 1]),
                       dict(chairPairs=1), dict(maxPositionError=1.e-3)):
            with self.subTest(change=change), self.assertRaises(ValueError):
                regressions(self.base, dict(self.current, **change))
