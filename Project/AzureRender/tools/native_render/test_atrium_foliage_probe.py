"""Check that measured height offsets keep paired decorations and world space intact."""

import copy
import unittest

import numpy as np

from .atrium_foliage_probe import pairs, projection, relocate, world_transform


def scene():
    def node(name, parent, rotation=(0, 0, 0), scale=(1, 1, 1)):
        data = dict(translation=[2., 3., -1.], rotation=list(rotation), scale=list(scale))
        return dict(id=name, resourceId=name, parentId=parent, components={"azure.transform": {"data": data}})
    return dict(resources=[dict(id=i, asset=i) for i in ["ring", "leaves"]],
                nodes=[node("scene", None, (13, 0, 90), (2, -1, 3)), node("ring", "scene"),
                       node("leaves", "scene"), node("other", "scene")])


ROLES = {"ring": "ring", "leaves": "leaves"}


def measurement(level):
    targets, prior = pairs(level, ROLES)["scene"]
    return dict(parent="scene", targets=targets, deltaY=.1, sourceY=prior[1, 3]+.1)


class FoliageTests(unittest.TestCase):
    def test_world_y_only(self):
        source = scene()
        result = relocate(source, [measurement(source)])
        self.assertEqual(source, scene())
        for i, node in enumerate(result["nodes"]):
            prior = world_transform(source, source["nodes"][i])
            if i in [1, 2]:
                prior[1, 3] += .1
            else:
                self.assertEqual(node, source["nodes"][i])
            np.testing.assert_allclose(world_transform(result, node), prior, atol=1.e-8)

    def test_incomplete_or_duplicate(self):
        for change in ["node", "resource", "role", "missing"]:
            level = scene()
            if change == "node":
                level["nodes"].append(copy.deepcopy(level["nodes"][1]))
            elif change == "resource":
                level["resources"].append(level["resources"][0])
            elif change == "role":
                level["nodes"][3]["resourceId"] = "leaves"
            else:
                del level["nodes"][1]
            with self.subTest(change=change), self.assertRaises(ValueError):
                pairs(level, ROLES)

    def test_rotated_pair_or_collision(self):
        for physical in [False, True]:
            level = scene()
            obj = level["nodes"][2]["components"]
            if physical:
                obj["azure.rigid-body"] = {}
            else:
                obj["azure.transform"]["data"]["rotation"][1] = 1.
            with self.assertRaises(ValueError):
                pairs(level, ROLES)

    def test_invalid_measurements(self):
        level = scene()
        row = measurement(level)
        for change in [dict(targets=["ring"]*2), dict(deltaY=-.36), dict(deltaY=np.nan),
                       dict(sourceY=0.), dict(sourceY=np.inf), dict(parent="other")]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                relocate(level, [row | change])
        with self.assertRaises(ValueError):
            relocate(level, [row, row])
        level["nodes"][0]["components"]["azure.transform"]["data"]["scale"][0] = 0
        with self.assertRaises(ValueError):
            relocate(level, [row])

    def test_zero_w_is_invalid(self):
        camera = np.zeros((45, 4))
        camera[32:36] = np.eye(4)
        point = np.ones((1, 3))
        jitter = np.zeros((20, 4))
        self.assertEqual(projection(point, camera, jitter, np.ones((1, 4))), [0., 0., 0.])
        with self.assertRaises(ValueError):
            projection(point, camera, jitter, np.zeros((1, 4)))


if __name__ == "__main__":
    unittest.main()
