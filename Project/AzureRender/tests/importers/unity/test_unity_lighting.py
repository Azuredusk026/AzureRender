"""Lighting controls on two independent Gallery bakes and malformed input."""
import json
from copy import deepcopy
from pathlib import Path
import tempfile
import unittest
from types import SimpleNamespace

from test_unity_import import compile_project, read
from test_unity_scenarios import ScenarioFixture
from unity_scenarios import scenario_lighting
from bundle_lighting import combine, publish


class AuthoredLighting(unittest.TestCase):
    def test_resident_profile_preserves_hud_bakes_and_controls(self):
        profiles = Path(__file__).resolve().parents[3] / "tools/importers/unity/profiles"
        profile = read(profiles / "roomscene_chiyin_runtime.json")
        names = profile["uiPresentation"]["residentLighting"]
        scenarios = profile["lightingScenarios"]
        self.assertEqual(profile["schemaVersion"], 1)
        self.assertCountEqual(names, ["day", "sunset", "night", "cloudy"])
        self.assertCountEqual(scenarios, names)
        day, night = scenarios["day"], scenarios["night"]
        self.assertGreater(day["sky"]["cloudCoverage"], 0)
        self.assertGreater(night["sky"]["starIntensity"], day["sky"]["starIntensity"])
        self.assertGreater(day["mainLight"]["intensity"], night["mainLight"]["intensity"])
        self.assertEqual(day["renderSettings"]["bloomStrength"], .3)
        self.assertEqual(night["renderSettings"]["bloomStrength"], .28)
        # Each bake owns its backdrop, while the window frame stays renderable.
        backdrops = {frozenset(row["sky"]["replaceNodes"]) for row in scenarios.values()}
        self.assertEqual(len(backdrops), len(names))
        compiler = SimpleNamespace(runtime_config=profile)
        for name in names:
            with self.subTest(preset=name):
                preset = scenario_lighting(compiler, name)
                expected = scenarios[name]
                self.assertEqual(preset, {"schemaVersion": 1, "preset": name, **expected})
                hidden = preset["sky"]["replaceNodes"]
                self.assertTrue(hidden)
                self.assertEqual(len(hidden), len(set(hidden)))
                self.assertTrue({"mesh-7133", "mesh-7176"}.isdisjoint(hidden))
                self.assertTrue(preset["mainLight"]["replaceDirectional"])
                self.assertNotIn("characterFill", preset)
                self.assertTrue(preset["renderSettings"]["bloomEnabled"])
                self.assertTrue(any(lamp["enabled"] and lamp["intensity"] > 0
                                    for lamp in preset["interiorLights"]))

    def test_post_curve_and_bloom_are_preserved_per_scenario(self):
        controls = {"toneMapping": True, "bloomThreshold": 1.1, "bloomScatter": .357}
        source = SimpleNamespace(runtime_config={"lightingScenarios": {"sky": {"renderSettings": controls}}})
        for curve in ("aces", "neutral"):
            controls["toneCurve"] = curve
            self.assertEqual(scenario_lighting(source, "sky")["renderSettings"], controls)
        for invalid in (None, 0, "warm", ["neutral"]):
            controls["toneCurve"] = invalid
            with self.assertRaisesRegex(ValueError, "toneCurve"):
                scenario_lighting(source, "sky")

    def test_interior_light_distance_response(self):
        lamp = {"id": "desk", "enabled": True, "colorTemperature": 3300, "radius": .9,
                "falloff": "range-power", "falloffExponent": 2.8, "specularScale": .25}
        scene = {"interiorLights": [deepcopy(lamp)]}
        source = SimpleNamespace(runtime_config={"lightingScenarios": {"work": scene}})
        self.assertEqual(scenario_lighting(source, "work")["interiorLights"], [lamp])
        for key, bad in (("falloff", "unsupported"), ("falloff", []), ("falloffExponent", 0),
                         ("radius", 0), ("radius", True), ("specularScale", -1), ("colorTemperature", 900)):
            scene["interiorLights"] = [{**lamp, key: bad}]
            with self.subTest(key=key, bad=bad), self.assertRaises(ValueError):
                scenario_lighting(source, "work")

    def test_resident_lighting_preserves_rig_and_excludes_backdrops(self):
        def panel(key):
            return {"id": key, "resourceId": key, "components": {"azure.renderable": {
                "type": "azure.renderable", "version": 1, "data": {"visible": True}}}}

        def bake(name):
            return {"nodes": [panel("room"), panel("proxy"),
                              {"id": "rig", "components": {"azure.animator": {"data": {"enabled": True}}}}],
                    "resources": [{"id": "room", "asset": "assets:/" + name + ".gltf"},
                                  {"id": "proxy", "asset": "assets:/plane.gltf"}],
                    "irradianceVolume": {"enabled": True, "asset": "assets:/" + name + ".aziv"},
                    "lightingScenario": {"schemaVersion": 1, "preset": name, "mainLight": {},
                                         "sky": {"replaceNodes": ["proxy"]}}}

        levels = [bake("warm"), bake("cool")]
        original = deepcopy(levels)
        for initial in (0, 1):
            resident = combine(levels, initial)
            self.assertEqual(levels, original)
            self.assertEqual(len(resident["resources"]), 3)
            self.assertEqual(sum("azure.animator" in n["components"] for n in resident["nodes"]), 1)
            variants = resident["lightingVariants"]["entries"]
            grids = resident["irradianceVolume"]["variants"]
            for i, variant in enumerate(variants):
                self.assertEqual(variant["activeNodes"], [grids[i]["activationNode"]])
                self.assertEqual(grids[i]["asset"], levels[i]["irradianceVolume"]["asset"])
            visible = [n["id"] for n in resident["nodes"] if n.get("resourceId")
                       and n["components"]["azure.renderable"]["data"]["visible"]]
            self.assertEqual(visible, variants[initial]["activeNodes"])
        levels[1]["irradianceVolume"] = deepcopy(levels[0]["irradianceVolume"])
        self.assertEqual(combine(levels)["irradianceVolume"], levels[0]["irradianceVolume"])
        levels[1]["lightingScenario"]["characterFill"] = {}
        with self.assertRaisesRegex(ValueError, "character fill"):
            combine(levels)
        del levels[1]["lightingScenario"]["characterFill"]
        levels[1]["nodes"][2]["components"]["azure.animator"]["data"]["enabled"] = False
        with self.assertRaisesRegex(ValueError, "static renderers"):
            combine(levels)

    def test_publish_resident_input_and_preserve_sources(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "assets").mkdir()
            names = ["East", "West"]
            config = {"schemaVersion": 1, "lightingScenarios": {name: {
                "mainLight": {"direction": [i or -1, -1, 0]}, "sky": {},
                "characterFill": {"color": [.3, .2, .1], "intensity": i}} for i, name in enumerate(names)}}
            entries = [{"name": name, "level": "assets:/" + name + ".azurelevel",
                        "project": name + ".azureproject"} for name in names]
            (root / "assets/scene.azurelevel").write_text(json.dumps({"lightmapScenarios": [{"variants": entries}]}))
            for entry in entries:
                (root / entry["project"]).write_text(json.dumps({"startupScene": entry["level"],
                                                                "runtime": {"input": {"move": [87]}}}))
                (root / "assets" / (entry["name"] + ".azurelevel")).write_text('{"nodes": [], "resources": []}')
            original = {f: f.read_bytes() for f in root.rglob("*") if f.is_file()}
            with self.assertRaisesRegex(ValueError, "already in use"):
                publish(root, config, names, 87)
            with self.assertRaisesRegex(ValueError, "known lighting"):
                publish(root, config, ["East", "Missing"], 84)
            result = publish(root, config, names, 84)
            self.assertEqual(result, read(root / "assets/lighting-resident.azurelevel"))
            self.assertEqual(read(root / "lighting-resident.azureproject")["runtime"]["input"],
                             {"move": [87], "lighting-cycle": [84]})
            self.assertIn("(index + 1) % 2", (root / "assets/lighting-cycle.lua").read_text())
            self.assertEqual([e["lightingScenario"]["characterFill"]["intensity"]
                              for e in result["lightingVariants"]["entries"]], [0, 1])
            self.assertEqual(original, {f: f.read_bytes() for f in original})

    def test_gallery_keeps_each_variant_and_the_irradiance_binding(self):
        with tempfile.TemporaryDirectory() as root:
            fixture = ScenarioFixture(root)
            fixture.compile()
            entries = {
                "Warm": {"sky": {"color": [1, .4, .2], "cloudCoverage": .33, "horizon": -.12},
                         "mainLight": {"direction": [-2, -1, 0], "replaceDirectional": True},
                         "renderSettings": {"exposure": .3, "whiteBalance": [5, -2]}},
                "Cool": {"sky": {"starIntensity": 1.2, "replaceNodes": [], "backgroundScale": 1.6},
                         "irradianceIntensity": .45,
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
                        {"sky": {"backgroundScale": 17}}, {"sky": {"backgroundScale": True}},
                        {"irradianceIntensity": -1}, {"irradianceIntensity": False},
                        {"characterFill": {"direction": [0, 0, 0]}}, {"characterFill": {"intensity": True}},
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
