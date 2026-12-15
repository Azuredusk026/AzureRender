"""Small fixtures for registered camera, measurement and scalar-only lamp controls."""

from copy import deepcopy
import math
import unittest

import numpy as np

from .room_graphics_reference import (check_camera, check_effect, effect_regions, lamp_control, regions,
                                      response, source_emission, uniform_emitter)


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
        tinted = lamp_control(source, 3.6, blue=.5)
        self.assertEqual(tinted["materials"][0]["emissiveFactor"].pop(), .5)
        tinted["materials"][0]["emissiveFactor"].append(1.)
        self.assertEqual(tinted, lamp_control(source, 3.6))
        for value in (True, -1, float("nan"), 1.1):
            with self.assertRaises(ValueError):
                lamp_control(source, 3.6, blue=value)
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

    def test_emission_binding(self):
        material = dict(name="mt_komono", shader="lilToon",
                        colors=[dict(name="_EmissionColor", value=dict.fromkeys("rgba", 1), propertyBlock=False)],
                        textures=[dict(name="_EmissionMap", texture="t_komono_00_emi", scale=dict(x=1, y=1),
                                       offset=dict(x=0, y=0))],
                        floats=[dict(name=k, value=v, propertyBlock=False) for k, v in
                                (("_UseEmission", 1), ("_UseEmission2nd", 0), ("_EmissionBlend", 1))])
        self.assertEqual(source_emission(material)["color"], [1]*4)
        for group, key, value in (("colors", "propertyBlock", True), ("floats", "value", 0),
                                  ("textures", "scale", dict(x=1, y=-1)), ("textures", "texture", "")):
            drift = deepcopy(material)
            drift[group][0][key] = value
            with self.assertRaises(ValueError):
                source_emission(drift)

    def test_uniform_texel_response(self):
        grade = dict(toneMappingEnabled=True, lut=dict(asset=""), tint=[1]*3, exposureEv=0, saturation=1, contrast=1)
        bloom = dict(enabled=True, strength=.34, threshold=1.05)
        white = uniform_emitter([255]*3, 1, 1, grade, bloom)
        self.assertEqual(white["glow"], [0]*3)
        self.assertAlmostEqual(white["aces"][0], 2.54/3.16)
        test = uniform_emitter([235, 194, 102], 3.6, .5, grade, bloom)
        self.assertEqual(test["packed"], [235, 194, 73])
        self.assertEqual(test["glow"][2], 0)
        self.assertGreater(test["glow"][1], 0)
        with self.assertRaises(ValueError):
            uniform_emitter([0]*3, 1, 1, {**grade, "lut": dict(asset="active")}, bloom)

    def test_qa_rejects_unmatched_lighting_and_camera(self):
        original = dict(qaCamera="none", qaLight="current", qaHarnessEnabled=False, qaPresentation="component",
                        qaExposureEv=0, qaIsolation="beauty", qaEffect="none", qaEffectState="enabled",
                        viewFogMatch="matched", bloomSettings=dict(enabled=True, strength=.34),
                        outlineSettings={}, gradeSettings=dict(exposureEv=-.63, saturation=.96, contrast=.99,
                                                               toneMappingEnabled=True, tint=[.96, 1.02, 1.04]))
        beauty = dict(original, qaCamera="scene", qaLight="scene", qaHarnessEnabled=True)
        check_effect(original, original, "scene")
        check_effect(original, beauty, "beauty")
        dark = dict(beauty, qaEffect="bloom", qaEffectState="disabled")
        check_effect(original, dark, "dark")
        grade = dict(beauty, qaIsolation="pre-grade", qaExposureEv=-.63,
                     gradeSettings=dict(exposureEv=-.63, saturation=1, contrast=1, toneMappingEnabled=False, tint=[1]*3))
        check_effect(original, grade, "grade")
        for change in (dict(qaCamera="full-body-front"), dict(qaLight="stylized-key"),
                       dict(viewFogMatch="camera-mismatch"), dict(qaEffectState="enabled"),
                       dict(qaHarnessEnabled=False), dict(bloomSettings={})):
            with self.assertRaises(ValueError):
                check_effect(original, {**dark, **change}, "dark")
        with self.assertRaises(ValueError):
            check_effect(original, {**grade, "qaExposureEv": 0}, "grade")

    def test_signed_response_and_clipping(self):
        rgb = np.zeros((720, 1280, 3), np.uint8)
        grade = rgb.copy()
        grade[204:213, 153:171] = [255, 100, 14]
        effect = effect_regions(rgb, grade)
        self.assertEqual(effect["bulb"]["diagnostic255"], [162, 0, 0])
        self.assertEqual(effect["bulb"]["meanRgb"], [-255, -100, -14])
        self.assertEqual(effect["rim"]["changed"], 0)
        with self.assertRaises(ValueError):
            effect_regions(rgb, grade[:, :1279])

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
