"""Check foot and cloth contact on independent analytic fixtures."""

import unittest
from types import SimpleNamespace

import numpy as np

from tools.npr_room.room_seat_contact import knee_for_target, project_fabric, sole_goal, triangles_cross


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


if __name__=="__main__":
    unittest.main()
