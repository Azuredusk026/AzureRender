"""Unit tests for dynamic Unity/Endfield Humanoid DOF muscle remapping."""
from __future__ import annotations

import engine_paths  # Shared tool imports for direct runs and discovery.
import math
import sys
import unittest
from pathlib import Path

import numpy as np

from endfield_native.humanoid_muscle_remap import (
    build_humanoid_dof_layout,
    muscle_to_local_quat,
    quat_mul,
    unity_to_gltf_trs,
)


def _axis_row(min_xyz, max_xyz):
    return {
        "m_PreQ": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
        "m_PostQ": {"X": 0.0, "Y": 0.0, "Z": 0.0, "W": 1.0},
        "m_Sgn": {"X": 1.0, "Y": 1.0, "Z": 1.0},
        "m_Limit": {
            "m_Min": {"X": min_xyz[0], "Y": min_xyz[1], "Z": min_xyz[2]},
            "m_Max": {"X": max_xyz[0], "Y": max_xyz[1], "Z": max_xyz[2]},
        },
    }


def _synthetic_avatar(foot_has_x: bool, toe_has_xz: bool) -> dict:
    # 22 skeleton nodes (0=Root, 1=Hips, 2..22=21 body slots matching m_HumanBoneIndex)
    axes = []
    nodes = [{"m_ParentId": -1, "m_AxesId": -1}]
    hbi = [-1] * 25
    # Slot -> (min_xyz, max_xyz)
    specs = {
        0: None,  # Hips
        7: ((-0.7, -0.7, -0.7), (0.7, 0.7, 0.7)),
        8: ((-0.7, -0.7, -0.7), (0.7, 0.7, 0.7)),
        9: ((-0.35, -0.35, -0.35), (0.35, 0.35, 0.35)),
        10: ((-0.7, -0.7, -0.7), (0.7, 0.7, 0.7)),
        11: ((-0.7, -0.7, -0.7), (0.7, 0.7, 0.7)),
        1: ((-1.0, -1.0, -1.5), (1.0, 1.0, 0.9)),
        3: ((-1.5, 0.0, -1.4), (1.5, 0.0, 1.4)),
        5: ((-0.35 if foot_has_x else 0.0, -0.5, -0.9), (0.35 if foot_has_x else 0.0, 0.5, 0.9)),
        20: ((-0.7 if toe_has_xz else 0.0, -0.9, -1.4 if toe_has_xz else 0.0), (0.7 if toe_has_xz else 0.0, 0.9, 1.4 if toe_has_xz else 0.0)),
        2: ((-1.0, -1.0, -1.5), (1.0, 1.0, 0.9)),
        4: ((-1.5, 0.0, -1.4), (1.5, 0.0, 1.4)),
        6: ((-0.35 if foot_has_x else 0.0, -0.5, -0.9), (0.35 if foot_has_x else 0.0, 0.5, 0.9)),
        21: ((-0.7 if toe_has_xz else 0.0, -0.9, -1.4 if toe_has_xz else 0.0), (0.7 if toe_has_xz else 0.0, 0.9, 1.4 if toe_has_xz else 0.0)),
        12: ((0.0, -0.26, -0.26), (0.0, 0.26, 0.52)),
        14: ((-1.5, -1.7, -1.0), (1.5, 1.7, 1.7)),
        16: ((-1.5, 0.0, -1.4), (1.5, 0.0, 1.4)),
        18: ((0.0, -0.7, -1.4), (0.0, 0.7, 1.4)),
        13: ((0.0, -0.26, -0.26), (0.0, 0.26, 0.52)),
        15: ((-1.5, -1.7, -1.0), (1.5, 1.7, 1.7)),
        17: ((-1.5, 0.0, -1.4), (1.5, 0.0, 1.4)),
        19: ((0.0, -0.7, -1.4), (0.0, 0.7, 1.4)),
    }
    for slot, lim in specs.items():
        node_idx = len(nodes)
        hbi[slot] = node_idx
        if lim is None:
            ax_id = -1
        else:
            ax_id = len(axes)
            axes.append(_axis_row(lim[0], lim[1]))
        nodes.append({"m_ParentId": 0, "m_AxesId": ax_id})
    return {
        "m_Avatar": {
            "m_Human": {
                "m_Skeleton": {"m_Node": nodes, "m_AxesArray": axes},
                "m_HumanBoneIndex": hbi,
            }
        }
    }


class HumanoidMuscleRemapTests(unittest.TestCase):
    def test_standard_unity_layout_has_55_body_muscles(self) -> None:
        layout, end = build_humanoid_dof_layout(_synthetic_avatar(False, False))
        self.assertEqual(end, 97)  # 42 + 55 = 97 (fingers start at 97)
        self.assertEqual(layout[2], (73, 72, 71))   # Right Upper Leg unshifted
        self.assertEqual(layout[12], (-1, 80, 79))  # Left Shoulder unshifted
        self.assertEqual(layout[13], (-1, 89, 88))  # Right Shoulder unshifted

    def test_endfield_extended_foot_toe_layout_shifts_by_3_and_6(self) -> None:
        layout, end = build_humanoid_dof_layout(_synthetic_avatar(True, True))
        self.assertEqual(end, 103)  # 42 + 61 = 103 (fingers start at 103, +6 shift)
        self.assertEqual(layout[5], (70, 69, 68))   # Left Foot 3-DOF
        self.assertEqual(layout[20], (73, 72, 71))  # Left Toes 3-DOF
        self.assertEqual(layout[2], (76, 75, 74))   # Right Upper Leg shifted +3
        self.assertEqual(layout[12], (-1, 86, 85))  # Left Shoulder shifted +6
        self.assertEqual(layout[13], (-1, 95, 94))  # Right Shoulder shifted +6

    def test_reflection_and_muscle_quaternion_unit_norm(self) -> None:
        ax = _axis_row((-1.0, -1.0, -1.0), (1.0, 1.0, 1.0))
        q = muscle_to_local_quat(ax, 0.5, -0.3, 0.7)
        self.assertAlmostEqual(float(np.linalg.norm(q)), 1.0, places=6)
        t_out, q_out = unity_to_gltf_trs(np.array([1.0, 2.0, 3.0]), q)
        self.assertTrue(np.allclose(t_out, [-1.0, 2.0, 3.0]))
        t_back, q_back = unity_to_gltf_trs(t_out, q_out)
        self.assertTrue(np.allclose(t_back, [1.0, 2.0, 3.0]))
        self.assertAlmostEqual(abs(float(np.dot(q_back, q))), 1.0, places=6)
        # Verify quaternion product is unit
        self.assertAlmostEqual(float(np.linalg.norm(quat_mul(q, q_out))), 1.0, places=6)


if __name__ == "__main__":
    unittest.main()
