import copy
import math
import unittest

import numpy as np

from .atrium_planar_audit import capsule_pixels, changed_area, paired_scene


class PlanarAuditTests(unittest.TestCase):
    def setUp(self):
        self.view = dict(cameraLens=dict(projection="perspective", offsetNdc=[0, 0],
                                         verticalFovRadians=math.pi / 2),
                         qaCameraPosition=[0, 1, 5], qaCameraTarget=[0, 1, 0], cameraUp=[0, 1, 0])
        self.rig = dict(planeY=0, center=[0, 1, 0], radius=.25, halfHeight=.5)
        transform = dict(scale=[1, 1, 1], rotation=[0, 0, 0], translation=[0, 0, 0])
        shape = dict(centerOffset=1, radius=.25, halfHeight=.5)
        nodes = [dict(id="hero", components={"azure.transform": dict(data=transform),
                                               "azure.character": dict(data=shape)})]
        nodes.extend(dict(id=f"moving-logistics-{i}", components={}) for i in range(10))
        self.off = dict(nodes=nodes, exposure=1.)
        self.on = copy.deepcopy(self.off)
        for node in self.on["nodes"]:
            node["components"]["azure.planar-source"] = dict(data=dict(enabled=True))
        self.on["nodes"].append(dict(id="plane", components={
            "azure.transform": dict(data=dict(transform, rotation=[90, 0, 0])),
            "azure.planar-reflector": dict(data=dict(enabled=True, markedOnly=True))}))

    def test_direct_and_reflected_positions(self):
        x, y = np.array([50, 50, 90, 50]), np.array([50, 70, 70, 80])
        args = self.view, self.rig, (101, 101), y, x
        np.testing.assert_array_equal(capsule_pixels(*args, reflected=False), [1, 0, 0, 0])
        np.testing.assert_array_equal(capsule_pixels(*args, reflected=True), [0, 1, 0, 0])

    def test_reject_unmatched_control_or_missing_source(self):
        original = copy.deepcopy(self.on)
        report = paired_scene(self.on, self.off)
        self.assertEqual(report["center"], self.rig["center"])
        self.assertEqual(self.on, original)
        with self.assertRaises(ValueError):
            paired_scene(self.on, dict(self.off, exposure=.8))
        del self.on["nodes"][0]["components"]["azure.planar-source"]
        with self.assertRaises(ValueError):
            paired_scene(self.on, self.off)

    def test_reject_incompatible_mirror(self):
        self.on["nodes"][-1]["components"]["azure.transform"]["data"]["rotation"] = [0, 0, 0]
        with self.assertRaises(ValueError):
            paired_scene(self.on, self.off)

    def test_pixel_counts_and_saturation_are_separate(self):
        dark = np.zeros((101, 101, 3), dtype=np.uint8)
        on = dark.copy()
        on[70, 50] = [255, 0, 255]
        on[50, 50] = 3
        delta = changed_area(self.view, self.rig, on, dark)
        self.assertEqual((delta["changed"], delta["above3"], delta["above10"]), (2, 1, 1))
        self.assertEqual((delta["reflectedCapsule"], delta["directCapsule"], delta["clipGrowth"]), (1, 0, 2))
        with self.assertRaises(ValueError):
            changed_area(self.view, self.rig, on, on)

    def test_reject_shifted_lens_or_invalid_side(self):
        coords = np.array([50])
        with self.assertRaises(ValueError):
            capsule_pixels(self.view, dict(self.rig, planeY=1), (101, 101), coords, coords, reflected=True)
        self.view["cameraLens"]["offsetNdc"] = [0, -.5]
        with self.assertRaises(ValueError):
            capsule_pixels(self.view, self.rig, (101, 101), coords, coords, reflected=True)


if __name__ == "__main__":
    unittest.main()
