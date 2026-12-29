"""Check foot and cloth contact on independent analytic fixtures."""

import unittest
from types import SimpleNamespace

import numpy as np

from tools.retarget_animation import world_matrices

from tools.npr_room.room_seat_contact import (
    align_chair_yaw_to_pelvis,
    clear_sole_penetration,
    evaluate_unity_curve,
    knee_for_target,
    project_fabric,
    resolve_backrest_crossings,
    resolve_armrest_crossings,
    seated_phase_weights,
    sole_goal,
    triangles_cross,
)


class SeatContactTests(unittest.TestCase):
    def test_both_leg_lengths_and_bend_plane_are_preserved_at_two_sizes(self):
        for size in (.68, 1.27):
            hip = size*np.array([0., .72, 0.])
            knee = size*np.array([.07, .48, .34])
            ankle = size*np.array([.02, .16, .37])
            target = size*np.array([.02, .095, .37])
            result = knee_for_target(hip,knee,ankle,target)
            np.testing.assert_allclose(np.linalg.norm(result-hip), np.linalg.norm(knee-hip), atol=1e-9)
            np.testing.assert_allclose(np.linalg.norm(result-target), np.linalg.norm(knee-ankle), atol=1e-9)
            self.assertGreater(result[2], hip[2])
            with self.assertRaisesRegex(ValueError,"authored leg reach"):
                knee_for_target(hip,knee,ankle,2*target-np.array([0,2,0]))

    def test_toe_and_heel_share_elevated_floor(self):
        ankle=np.array([0,.22,0])
        toe=np.array([[-.035,.07,-.15],[.035,.07,-.15]])
        heel=np.array([[-.035,.105,.08],[.035,.105,.08]])
        floor=.041
        target,turn=sole_goal(ankle,toe,heel,floor)
        aligned=(np.vstack((toe,heel))-ankle)@turn.T+target
        np.testing.assert_allclose(aligned[:,1],floor+.001,atol=2e-8)

    def test_sole_clearance_preserves_pitch_and_other_foot(self):
        def pose(position):
            return [np.array(position, dtype=float), np.array([0., 0., 0., 1.]), np.ones(3)]

        parents = [-1, 0, 1, 2, 0, 4, 5]
        local = [pose([0, 0, 0]), pose([-.2, .7, 0]), pose([0, -.3, -.15]),
                 pose([0, -.37, .2]), pose([.2, .7, 0]), pose([0, -.3, -.15]),
                 pose([0, -.29, .2])]
        groups = {"left-toe": [0], "left-heel": [1], "right-toe": [2], "right-heel": [3]}

        def vertices(matrices):
            return np.asarray([(matrices[bone] @ offset)[:3]
                               for bone in (3, 6)
                               for offset in ([0, -.05, -.1, 1], [0, -.04, .07, 1])])

        skin = SimpleNamespace(parents=parents, legs={"Left": (1, 2, 3), "Right": (4, 5, 6)}, vertices=vertices)
        before = world_matrices(local, parents)
        _, after = clear_sole_penetration(skin, local, groups, 0)
        self.assertAlmostEqual(vertices(after)[:2, 1].min(), .001)
        np.testing.assert_allclose(after[3][:3, :3], before[3][:3, :3], atol=1e-9)
        np.testing.assert_allclose(vertices(after)[2:], vertices(before)[2:], atol=1e-9)

    def test_armrest_relief_clears_contact_and_spreads_to_adjacent_faces(self):
        points = np.array([[0., .49, 0.], [.1, .52, 0.], [0., .52, .1], [-.04, .52, .04]])
        obstacle = np.array([[[-.03, .51, -.03], [.1, .51, -.03], [-.03, .51, .1]]])
        skin = SimpleNamespace(position=points, triangles=np.array([[0, 1, 2], [0, 2, 3]]),
                               vertices=lambda _, delta=None: points if delta is None else points + delta,
                               vertex_maps=lambda _: np.broadcast_to(np.eye(4), (4, 4, 4)))
        self.assertGreater(triangles_cross(points[skin.triangles], obstacle), 0)
        delta = resolve_armrest_crossings(skin, [(None, np.eye(4), np.zeros_like(points))],
                                         obstacle, clearance=.008)
        self.assertEqual(triangles_cross((points + delta)[skin.triangles], obstacle), 0)
        self.assertGreater(delta[0, 1], .02)

    def test_garment_face_is_corrected_when_its_corners_miss_the_seat(self):
        points=np.array([[-1,.49,-1],[1,.49,-1],[0,.49,2]])
        seat=np.array([[[-.16,.52,-.16],[.16,.52,-.16],[0,.52,.16]]])
        hip=np.eye(4)
        hip[1,3]=.52
        skin=SimpleNamespace(position=points,legs={"Left":(0,),"Right":(0,)},
            triangles=np.array([[0,1,2]]),vertices=lambda *_: points,
            vertex_maps=lambda _: np.broadcast_to(np.eye(4),(3,4,4)))
        delta=project_fabric(skin,[([hip],np.eye(4))],seat,.003)
        np.testing.assert_allclose(delta[:,1],.033,atol=1e-9)
        np.testing.assert_allclose(delta[:,[0,2]],0,atol=1e-9)

    def test_projections_only_count_at_a_surface_crossing(self):
        fabric=np.array([[[-1,0,0],[1,0,0],[0,1,0]]],dtype=float)
        cross=np.array([[[0,.3,-1],[0,.3,1],[.6,.8,.2]]],dtype=float)
        self.assertEqual(triangles_cross(fabric,cross),1)
        self.assertEqual(triangles_cross(cross,fabric),1)
        self.assertEqual(triangles_cross(fabric,cross+[0,2,0]),0)
        self.assertEqual(triangles_cross(fabric,fabric),0)

    def test_chair_yaw_phase_lock_eliminates_swivel_lag_while_preserving_standing(self):
        # Chair lags 13 degrees behind pelvis while seated, then stands up and stays fixed.
        pelvis_deg = np.array([0.0, -30.0, -60.0, -88.0, -90.0])
        chair_deg = np.array([0.0, -17.0, -47.0, -87.6, -87.6])
        chair_q = np.column_stack([
            np.zeros_like(chair_deg),
            np.sin(np.radians(chair_deg) * 0.5),
            np.zeros_like(chair_deg),
            np.cos(np.radians(chair_deg) * 0.5),
        ])
        weights = seated_phase_weights([0.58, 0.59, 0.60, 0.94, 0.95], rest_height=0.58)
        aligned = align_chair_yaw_to_pelvis(chair_q, np.radians(pelvis_deg), weights)
        out_deg = np.degrees(2.0 * np.arctan2(aligned[:, 1], aligned[:, 3]))
        # Seated frames match pelvis to < 0.1 deg; standing frames retain chair yaw (-87.6 deg).
        np.testing.assert_allclose(out_deg[:3], pelvis_deg[:3], atol=0.1)
        np.testing.assert_allclose(out_deg[3:], chair_deg[3:], atol=0.1)

    def test_backrest_clearance_pushes_penetrating_garment_forward(self):
        # Garment triangle crosses backrest plane at z=0.20, y=0.65.
        points = np.array([[-0.1, 0.60, 0.15], [0.1, 0.60, 0.15], [0.0, 0.72, 0.25]], dtype=float)
        back = np.array([[[-0.25, 0.55, 0.20], [0.25, 0.55, 0.20], [0.0, 0.90, 0.20]]], dtype=float)
        hip = np.eye(4); hip[1, 3] = 0.58
        skin = SimpleNamespace(
            position=points,
            legs={"Left": (0,), "Right": (0,)},
            triangles=np.array([[0, 1, 2]]),
            vertices=lambda _, d=None: points if d is None else points + d,
            vertex_maps=lambda _: np.broadcast_to(np.eye(4), (3, 4, 4)),
        )
        self.assertEqual(triangles_cross(points[skin.triangles], back), 1)
        delta = resolve_backrest_crossings(skin, [([hip], np.eye(4))], back, np.zeros_like(points), clearance=0.008)
        cleared = points + delta
        self.assertEqual(triangles_cross(cleared[skin.triangles], back), 0)
        self.assertLessEqual(cleared[:, 2].max(), 0.193)

    def test_unity_curve_guards_infinite_tangents(self):
        keys = [
            {"time": 0.0, "value": {"x": 0.0, "y": 0.0, "z": 0.0, "w": 1.0}, "outSlope": {"x": float("inf"), "y": 0.0, "z": 0.0, "w": 0.0}},
            {"time": 1.0, "value": {"x": 0.0, "y": 0.5, "z": 0.0, "w": 0.866}, "inSlope": {"x": float("inf"), "y": 0.0, "z": 0.0, "w": 0.0}},
        ]
        val = evaluate_unity_curve(keys, 0.5, 4)
        self.assertTrue(np.isfinite(val).all())
        np.testing.assert_allclose(val[0], 0.0, atol=1e-9)
        self.assertAlmostEqual(val[1], 0.25, places=3)


if __name__=="__main__":
    unittest.main()
