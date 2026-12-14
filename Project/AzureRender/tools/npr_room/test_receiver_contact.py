import unittest

import numpy as np

from tools.npr_room.receiver_contact import combine_coverage, visibility_mask
from tools.npr_room.room_local_shadows import influence, world_transform


class ContactTests(unittest.TestCase):
    def setUp(self):
        self.sheet = np.array([[[-.4, .02, -.4], [.4, .02, -.4], [-.4, .02, .4]],
                               [[.4, .02, -.4], [.4, .02, .4], [-.4, .02, .4]]])

    def sample(self, mesh, reach=.24):
        return visibility_mask(mesh, 0., [-1, -1], [2, 2], (80, 48), reach=reach, samples=24)

    def test_local_occlusion_respects_height_and_union(self):
        mask = self.sample(self.sheet)
        self.assertEqual(mask.shape, (48, 80))
        self.assertEqual(mask[24, 40], 1.)
        self.assertEqual(mask[0, 0], 0.)
        self.assertGreater(mask[24, 56], 0.)
        np.testing.assert_array_equal(self.sample(np.vstack((self.sheet, self.sheet))), mask)
        for h in (-.03, .25):
            self.assertFalse(self.sample(self.sheet+[0, h, 0]).any())

    def test_crossing_geometry_and_mask_safety(self):
        self.sheet[0, 0, 1] = -.04
        self.sheet[0, 2, 1] = 1.
        value = self.sample(self.sheet)
        self.assertTrue(value.any())
        self.assertTrue(np.all((value >= 0.) & (value <= 1.)))
        direct = np.full(value.shape, 42, dtype='uint8')
        np.testing.assert_array_equal(combine_coverage(direct, value, 0.), direct)
        covered = combine_coverage(direct, value, .75)
        self.assertTrue(np.all(covered >= direct))
        with self.assertRaises(ValueError):
            self.sample(self.sheet, 0.)
        with self.assertRaises(ValueError):
            combine_coverage(direct, value+2, 1.)

    def test_anchored_light_and_scene_hierarchy(self):
        nodes = {"case": {"components": {"azure.transform": {"data": {"translation": [1, 0, 1]}}}},
                 "lamp": {"components": {}, "parentId": "case"}}
        anchor = world_transform(nodes, "lamp")[:3, 3]
        data = dict(rows=np.eye(3).tolist(), extent=[1, 2, 3], offset=[0, 0, 0])
        box = influence(anchor, data)
        np.testing.assert_allclose(np.array(box["worldToBox"]) @ [1, 0, 1, 1], 0.)
        nodes["case"]["parentId"] = "lamp"
        with self.assertRaises(ValueError):
            world_transform(nodes, "lamp")
        with self.assertRaises(ValueError):
            influence(anchor, dict(data, extent=[1, 1, 0]))
