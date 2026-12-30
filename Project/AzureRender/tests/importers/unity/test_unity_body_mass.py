"""Synthetic humanoid body centres and unconsumed effector targets."""
import math
from pathlib import Path
import tempfile
import unittest

import numpy as np

from test_unity_avatar import AvatarFixture, scalar
from test_unity_import import read, values


class BodyMassTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.rig = rig = AvatarFixture(Path(directory.name))
        rig.bones.append({"m_HumanName": "Hips", "m_BoneName": "Hinge",
                          "m_Limit": {"m_Modified": 1, "m_Min": {}, "m_Max": {}}})
        self.chest = next(data for _, key, _, data in rig.scene if key == 71)
        self.chest.update(m_Father={"fileID": 61}, m_LocalPosition={"x": 0, "y": 1, "z": 0})
        next(row for row in rig.hold["m_FloatCurves"] if row["path"] == "Left")["path"] = "Hinge/Left"
        self.human = rig.avatar["m_Avatar"]["m_Human"]["data"]
        self.human["m_HumanBoneMass"] = [1] + [0]*7 + [3]
        rig.axis["m_Length"] = 2
        rig.hold["m_FloatCurves"].extend(scalar("RootT." + name, value, value)
                                         for name, value in zip("xyz", [0, 1, 0]))
        rig.hold["m_FloatCurves"].append(scalar("LeftHandT.x", 0, .5))

    def bake(self):
        folder, report = self.rig.compile()
        avatar, = report["humanoid"]
        model = read(folder / report["bindings"][1]["mesh"])
        clip = model["animations"][0]

        def positions(node):
            sampler, = [clip["samplers"][row["sampler"]] for row in clip["channels"]
                        if row["target"] == {"node": node, "path": "translation"}]
            return values(model, sampler["output"])[[0, -1]]

        return positions(avatar["bones"]["Hips"]), positions(avatar["goalNodes"]["LeftHand"])

    def test_moving_segment_centres_hold_the_body_target_without_moving_the_hand_goal(self):
        hips, goal = self.bake()
        # Chest rotates -1.2 radians about Z. Its midpoint has 3/4 of the mass.
        np.testing.assert_allclose(hips, [[-.75, .25, 0],
                                         [-.75*math.cos(1.2), .25+.75*math.sin(1.2), 0]], atol=1e-6)
        np.testing.assert_allclose(goal, [[0, 1, 0], [.5, 1, 0]], atol=1e-6)

    def test_post_rotation_defines_the_bone_axis_before_local_scale(self):
        self.rig.axis["m_PostQ"] = {"z": 1, "w": 1}
        self.chest["m_LocalScale"] = {"x": 3, "y": 2, "z": 1}
        hips, _ = self.bake()
        # Local +Y is stretched by 2. The animated inverse post-rotation takes it back to +X.
        np.testing.assert_allclose(hips[0], [-1.5, .25, 0], atol=1e-6)

    def test_scaled_parent_and_human_scale_are_applied_once(self):
        next(data for _, key, _, data in self.rig.scene if key == 61)["m_LocalScale"] = dict(x=2, y=3, z=1)
        self.human["m_Scale"] = 2
        hips, goal = self.bake()
        np.testing.assert_allclose(hips[0], [-1.5, -.25, 0], atol=1e-6)
        np.testing.assert_allclose(goal[-1], [1, 2, 0], atol=1e-6)

    def test_missing_length_keeps_a_point_mass_at_the_joint(self):
        self.rig.axis.pop("m_Length")
        hips, _ = self.bake()
        np.testing.assert_allclose(hips, [[0, .25, 0]]*2, atol=1e-6)

    def test_zero_mass_bone_does_not_move_the_root(self):
        self.human["m_HumanBoneMass"][-1] = 0
        hips, _ = self.bake()
        np.testing.assert_allclose(hips, [[0, 1, 0]]*2, atol=1e-6)

    def test_negative_length_is_rejected(self):
        self.rig.axis["m_Length"] = -2
        with self.assertRaisesRegex(ValueError, "m_Length"):
            self.rig.compile()

    def test_nonfinite_mass_is_rejected(self):
        self.human["m_HumanBoneMass"][8] = "NaN"
        with self.assertRaisesRegex(ValueError, "m_HumanBoneMass"):
            self.rig.compile()
