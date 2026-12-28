"""Lighting controls on two independent Gallery bakes and malformed input."""
import json
import tempfile
import unittest
from types import SimpleNamespace

from test_unity_import import compile_project, read
from test_unity_scenarios import ScenarioFixture
from unity_scenarios import scenario_lighting


class AuthoredLighting(unittest.TestCase):
    def test_gallery_keeps_each_variant_and_the_irradiance_binding(self):
        with tempfile.TemporaryDirectory() as root:
            fixture = ScenarioFixture(root)
            fixture.compile()
            entries = {
                "Warm": {"sky": {"color": [1, .4, .2], "cloudCoverage": .33, "horizon": -.12},
                         "mainLight": {"direction": [-2, -1, 0], "replaceDirectional": True},
                         "renderSettings": {"exposure": .3, "whiteBalance": [5, -2]}},
                "Cool": {"sky": {"starIntensity": 1.2, "replaceNodes": []},
                         "interiorLights": [{"id": "bulb", "enabled": False}],
                         "renderSettings": {"bloomEnabled": True, "bloomStrength": .18}},
            }
            profile = fixture.root / "profile.json"
            profile.write_text(json.dumps({"schemaVersion": 1, "lightingScenarios": entries}))
            out = fixture.root / "lit"
            report = compile_project(fixture.assets.parent, "Assets/Gallery.unity", out, runtime_config=profile)
            variants = report["lightmapScenarios"][0]["variants"]
            self.assertEqual([item["name"] for item in variants], ["Warm", "Cool"])
            for variant in variants:
                level = read(out / "assets" / variant["level"].split("/")[-1])
                expected = {"schemaVersion": 1, "preset": variant["name"], "interiorLights": [],
                            **entries[variant["name"]]}
                self.assertEqual(level["lightingScenario"], expected)
                self.assertEqual(variant["lightingScenario"], expected)
                self.assertIn("irradianceVolume", level)

    def test_reject_invalid_controls_and_ambiguous_targets(self):
        self.assertIsNone(scenario_lighting(SimpleNamespace(), "Studio"))
        for invalid in ({"mainLight": {"direction": [0, 0, 0]}}, {"sky": {"cloudCoverage": 2}},
                        {"sky": {"horizon": float("nan")}}, {"sky": {"starIntensity": -1}},
                        {"sky": {"replaceNodes": ["plane", "plane"]}}, {"sky": {"replaceNodes": [""]}},
                        {"interiorLights": [{"id": "a"}, {"id": "a"}]},
                        {"interiorLights": [{"id": "a", "enabled": "false"}]},
                        {"renderSettings": {"exposure": True}}, {"renderSettings": {"vignetteStrength": 2}},
                        {"renderSettings": {"whiteBalance": 8}}, {"renderSettings": {"bloomStrength": -1}},
                        {"renderSettings": {"renderer": "anything"}}):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                scenario_lighting(SimpleNamespace(runtime_config={"lightingScenarios": {"Studio": invalid}}),
                                  "Studio")
