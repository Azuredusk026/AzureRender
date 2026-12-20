import copy
import unittest

import cv2
import numpy as np

from .atrium_expression_audit import EYES, PROTECTED, angle, pose_check, pupils


class ExpressionAuditTests(unittest.TestCase):
    def pose(self):
        base = dict(index=-1, world=list(range(16)), localRotation=[0., 0., 0., 1.])
        times = np.linspace(0., 64/60, 64)
        rows = []
        for frame, phase in enumerate(times):
            body = [dict(base, index=i, name=str(i)) for i in PROTECTED]
            body.extend(dict(base, index=i, name=name) for i, name in EYES.items())
            layer = dict(id="focus", clip=10, seconds=phase, weight=.45)
            node = dict(morphs=[0., .5], joints=body, animation=dict(clipLayers=[layer]))
            rows.append(dict(frame=frame, nodes=dict(hero=node)))
        return rows

    def test_opposite_rotations_and_missing_norm(self):
        rotation = np.array([[0., 0., .6, .8]])
        self.assertAlmostEqual(angle(rotation, -rotation)[0], 0.)
        with self.assertRaises(ValueError):
            angle(rotation, np.zeros_like(rotation))

    def test_protect_body_and_morphs(self):
        original = self.pose()
        changed = copy.deepcopy(original)
        changed[9]["nodes"]["hero"]["joints"][-1]["localRotation"] = [0., .01, 0., .99995]
        report = pose_check(changed, original, 10, len(original))
        self.assertGreater(report["degrees"]["eyeLfJoint"]["stepMax"], 1)
        changed[8]["nodes"]["hero"]["joints"][1]["world"] = [0]*16
        with self.assertRaises(ValueError):
            pose_check(changed, original, 10, len(original))
        changed = copy.deepcopy(original)
        changed[8]["nodes"]["hero"]["morphs"][0] = .05
        with self.assertRaises(ValueError):
            pose_check(changed, original, 10, len(original))

    def test_frame_and_expression_clock(self):
        original = self.pose()
        with self.assertRaises(ValueError):
            pose_check(original[:-1], original, 10, len(original))
        with self.assertRaises(ValueError):
            pose_check(original, original, 1, len(original))
        original[21]["nodes"]["hero"]["animation"]["clipLayers"][0]["seconds"] = 1.
        with self.assertRaises(ValueError):
            pose_check(original, original, 10, len(original))

    def test_two_valid_irises_and_occlusion(self):
        image = np.zeros((540, 960, 3), np.uint8)
        for x in (360, 600):
            cv2.circle(image, (x, 242), 18, (130, 150, 120), -1)
            cv2.circle(image, (x, 242), 5, (18, 200, 200), -1)
        bgr = cv2.cvtColor(image, cv2.COLOR_HSV2BGR)
        self.assertTrue(np.array_equal(pupils(bgr), [[100, 82], [340, 82]]))
        bgr[:, 400:] = 0
        with self.assertRaises(ValueError):
            pupils(bgr)
