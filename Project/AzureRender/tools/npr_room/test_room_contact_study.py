"""Verify the original actor against the public sliding handle and supporting surfaces."""
import json
from pathlib import Path
import unittest

import numpy as np

from tools.npr_room.room_contact_study import ACTION_SECONDS, grips, read_sash, window_pose
from tools.retarget_animation import qmatrix


ROOT = Path(__file__).resolve().parents[2]


class RoomContactStudyTest(unittest.TestCase):
    def test_grip_follows_both_native_curves_and_returns_to_the_standing_pose(self):
        source = json.loads((ROOT/"examples/npr-room/assets/window/sash.gltf").read_bytes())
        _, bounds, tracks = read_sash(source)
        offset, seat = np.array([3.68,0,0]), np.array([2.96,.72,.536])
        for name, (times, slide) in tracks.items():
            with self.subTest(name=name):
                self.assertAlmostEqual(abs(float(slide[-1,2]-slide[0,2])),.76,places=6)
                for clock in (0.,.12,.29,.43):
                    target = grips(bounds,offset,seat,times,slide,clock)
                    keys = window_pose(.4+clock,target)
                    shoulder = keys["hips"]+[-.27,.51,0]
                    upper = qmatrix(keys["right-arm"])
                    lower = upper@qmatrix(keys["right-forearm"])
                    wrist = shoulder+upper@[0,-.27,0]+lower@[0,-.25,0]
                    np.testing.assert_allclose(wrist,target,atol=1e-7)
                np.testing.assert_allclose(window_pose(0,target)["hips"],window_pose(ACTION_SECONDS,target)["hips"])
