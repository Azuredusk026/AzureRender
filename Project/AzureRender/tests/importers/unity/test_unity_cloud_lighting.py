"""Check that the sky lighting contract uses linear radiance and a separate probe gain."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_window_views import cloud_lighting, sky_parameters


class CloudLightingTests(unittest.TestCase):
    def test_highlights_and_horizon_are_not_replaced_by_ambient_light(self):
        source = {
            "cloudColor": {"r": .7, "g": .4, "b": .2},
            "cloudHighlightColor": {"r": 11.3, "g": 3.4, "b": 1.1},
            "highAltitudeCloudColor": {"r": 1.7, "g": 1.5, "b": 1.3},
            "ambientLightHorizonColor": {"r": .6, "g": .5, "b": .4},
            "cloudSunHighlightFalloff": "19.1",
        }
        sky = cloud_lighting(source, 3)
        self.assertEqual(sky["cloudLighting"], 1)
        self.assertEqual(sky["cloudHighlightColor"], [11.3, 3.4, 1.1])
        self.assertEqual(sky["hazeColor"], [.6, .5, .4])
        self.assertEqual(sky["highAltitudeCloudColor"], [1.7, 1.5, 1.3])
        self.assertEqual(sky["cloudSunHighlightFalloff"], 19.1)
        self.assertAlmostEqual(sky["backgroundScale"] * 3, 1)
        self.assertEqual(cloud_lighting({"cloudColor": source["cloudColor"]}, 1), {})
        with self.assertRaises(ValueError):
            cloud_lighting(dict(source, cloudColor={"r": "bad"}), 1)

    def test_direction_and_ranges(self):
        override = {"cloudLightDirection": [-.8, -.6, 0]}
        self.assertEqual(sky_parameters(override, "sky"), override)
        for invalid in ({"cloudLighting": 1.2}, {"cloudSunHighlightFalloff": 0},
                        {"cloudHighlightColor": [4, -1, 1]}, {"cloudLightDirection": [0, 0, 0]},
                        {"hazeColor": [1, 2, float("nan")]}, {"highAltitudeCloudColor": [0, 100, 0]}):
            with self.subTest(sky=invalid), self.assertRaises(ValueError):
                sky_parameters(invalid, "sky")


if __name__ == "__main__":
    unittest.main()
