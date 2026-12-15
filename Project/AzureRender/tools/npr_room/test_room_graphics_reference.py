"""Small fixtures for registered camera, measurement and scalar-only lamp controls."""

from copy import deepcopy
import math
import unittest

import numpy as np

from .room_graphics_reference import check_camera, lamp_control, regions, response


class RoomReferenceTests(unittest.TestCase):
    def test_registered_camera(self):
        source = dict(width=1280, height=720, position=dict(x=1., y=2., z=3.),
                      rotation=dict(x=0., y=0., z=0., w=1.), near=.05, far=1000.,
                      projection=dict(m02=0, m12=0, m11=2., m00=1.125))
        capture = dict(width=1280, height=720, qaCameraPosition=[1., 2., -3.], qaCameraTarget=[1., 2., -4.],
                       cameraUp=[0., 1., 0.], viewFogMatch="matched", cameraLens=dict(projection="perspective",
                       offsetNdc=[0, 0], nearPlane=.05, farPlane=1000., verticalFovRadians=2*math.atan(.5)))
        self.assertLess(max(check_camera(source, capture)), 1e-8)
        for key, value in (("width", 640), ("viewFogMatch", "none"), ("qaCameraTarget", [1., 2., -3.]),
                           ("cameraUp", [0, float("nan"), 1])):
            with self.assertRaises(ValueError):
                check_camera(source, {**capture, key: value})

    def test_fixture_control(self):
        source = dict(materials=[dict(name="mt_komono", emissiveTexture={"index": 1}, emissiveFactor=[1., 1., 1.],
                      extensions={"KHR_materials_emissive_strength": {"emissiveStrength": 1.6}})])
        retained = deepcopy(source)
        test = lamp_control(source, 3.6)
        self.assertEqual(source, retained)
        strength = test["materials"][0]["extensions"]["KHR_materials_emissive_strength"]
        self.assertEqual(strength["emissiveStrength"], 3.6)
        with self.assertRaises(ValueError):
            lamp_control(test, 3.6)
        strength["emissiveStrength"] = 1.6
        self.assertEqual(source, test)
        for strength in (0, -1, True, float("nan"), 4.0):
            with self.assertRaises(ValueError):
                lamp_control(source, strength)

    def test_empty_and_unmatched_samples(self):
        rgb = np.zeros((720, 1280, 3), np.uint8)
        self.assertIsNone(regions(rgb, rgb)["bulb"]["edgeMae"])
        for sample in (rgb[:, :640], rgb.astype(float)):
            with self.assertRaises(ValueError):
                regions(rgb, sample)
        self.assertFalse(response(rgb, rgb, rgb)["lampAndBulbImproved"])

    def test_change_and_spill(self):
        ref = np.zeros((720, 1280, 3), np.uint8)
        base = ref.copy()
        ref[204:213, 153:171] = 120
        candidate = ref.copy()
        report = response(ref, base, candidate)
        self.assertTrue(report["lampAndBulbImproved"])
        self.assertEqual(report["changedBounds"], [153, 204, 171, 213])
        candidate[375, 190] = 1
        self.assertFalse(response(ref, base, candidate)["lampAndBulbImproved"])


if __name__ == "__main__":
    unittest.main()
