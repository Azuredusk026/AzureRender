"""Keep lighting experiments separate from the active importer profile."""
from copy import deepcopy
import json
from pathlib import Path
import tempfile
import unittest

from native_render.lighting_profile import publish


class LightingProfileTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.base = Path(scratch.name)
        self.source = self.base / "runtime.json"
        self.destination = self.base / "edition"
        self.preset = self.base / "preset.json"
        self.runtime = {
            "schemaVersion": 1, "materialProfiles": "material.json",
            "uiPresentation": {"scenery": {"profile": "sky.json", "images": {"Disk": {"texture": "_Map"}}}},
            "lightingScenarios": {"noon": {"sky": {"replaceNodes": ["mesh"]}, "interiorLights": [
                {"id": "A", "intensity": 1}, {"id": "B", "radius": 7}]}}, "story": ["stay"]}
        self.material = {"schemaVersion": 1, "rules": [
            {"material": {"guid": f"{i+1:032x}", "fileID": "2100000"}, "class": c, "radianceScale": .7}
            for i, c in enumerate(["skin", "hair", "hair"])]}
        self.sky = {"schemaVersion": 1, "entries": [
            {"name": "Clear", "sky": {"gradientMix": .5}, "activeNodes": ["a"]},
            {"name": "Disk", "sky": {}}]}
        self.profile = {
            "schemaVersion": 1,
            "lightingScenarios": {"noon": {"irradianceIntensity": .46, "sky": {"intensity": 2},
                                            "interiorLights": [{"id": "B", "intensity": .9}]}},
            "skyViews": {"Clear": {"cloudDepth": .8}},
            "materials": {"hair": {"angelRing": {"width": .1, "strength": .4, "color": [1, 1, 1],
                                                  "anisotropy": .3, "elevation": .4}}}}

    def run_profile(self):
        for path, value in ((self.source, self.runtime), (self.preset, self.profile),
                            (self.base / "material.json", self.material), (self.base / "sky.json", self.sky)):
            path.write_text(json.dumps(value), encoding="utf-8")
        publish(self.source, self.preset, self.destination)

    def test_merge_by_identity_preserves_controls_and_bindings(self):
        self.run_profile()
        table = json.loads((self.destination / self.source.name).read_bytes())
        self.assertEqual(json.loads(self.source.read_bytes()), self.runtime)
        self.assertEqual(table["story"], self.runtime["story"])
        self.assertEqual(table["uiPresentation"], self.runtime["uiPresentation"])
        noon = table["lightingScenarios"]["noon"]
        self.assertEqual(noon["sky"], {"replaceNodes": ["mesh"], "intensity": 2})
        self.assertEqual(noon["interiorLights"], [{"id": "A", "intensity": 1},
                                                  {"id": "B", "radius": 7, "intensity": .9}])
        sky = json.loads((self.destination / "sky.json").read_bytes())
        self.assertEqual(sky["entries"][0]["sky"], {"gradientMix": .5, "cloudDepth": .8})
        self.assertEqual(sky["entries"][0]["activeNodes"], ["a"])
        rules = json.loads((self.destination / "material.json").read_bytes())["rules"]
        self.assertEqual(rules[0], self.material["rules"][0])
        for row in rules[1:]:
            self.assertEqual(row["angelRing"]["strength"], .4)
            self.assertEqual(row["radianceScale"], .7)
        with self.assertRaises(FileExistsError):
            self.run_profile()

    def test_room_profile_preserves_unrelated_runtime_and_window_data(self):
        tools = Path(__file__).resolve().parent
        source = tools / "importers/unity/profiles/roomscene_chiyin_runtime.json"
        preset = tools / "native_render/roomscene-lighting.json"
        initial = json.loads(source.read_bytes())
        changes = json.loads(preset.read_bytes())
        result = json.loads(publish(source, preset, self.destination).read_bytes())
        original_table = initial.pop("lightingScenarios")
        published_table = result.pop("lightingScenarios")
        self.assertEqual(initial, result)
        self.assertEqual(original_table.keys(), published_table.keys())
        self.assertEqual(set(changes["lightingScenarios"]), {"day", "sunset", "night", "cloudy"})
        for name, patch in changes["lightingScenarios"].items():
            current = published_table[name]
            self.assertEqual(current["sky"]["intensity"], patch["sky"]["intensity"])
            self.assertEqual(current["sky"].get("replaceNodes"), original_table[name]["sky"].get("replaceNodes"))
            self.assertEqual([r["id"] for r in current["interiorLights"]],
                             [r["id"] for r in original_table[name]["interiorLights"]])
        window = initial["uiPresentation"]["scenery"]["profile"]
        expected = json.loads((source.parent / window).read_bytes())
        self.assertEqual(len(expected["entries"]), 29)
        for row in expected["entries"]:
            if row["name"] in changes["skyViews"]:
                row.setdefault("sky", {}).update(changes["skyViews"][row["name"]])
        self.assertEqual(json.loads((self.destination / window).read_bytes()), expected)

    def test_room_preserves_source_materials_and_authoritative_light_sets(self):
        tools = Path(__file__).resolve().parent
        source = tools / "importers/unity/profiles/roomscene_chiyin_runtime.json"
        preset = tools / "native_render/roomscene-lighting.json"
        inputs = json.loads(preset.read_bytes())
        self.assertFalse(inputs.get("materials"))
        material = json.loads(source.read_bytes())["materialProfiles"]
        published = json.loads(publish(source, preset, self.destination).read_bytes())
        self.assertNotIn("residentLightReceivers", published["uiPresentation"])
        actual = json.loads((self.destination / material).read_bytes())
        self.assertEqual(actual, json.loads((source.parent / material).read_bytes()))
        for rule in actual["rules"]:
            self.assertEqual(set(rule), {"class", "material"})
        selectors = set()
        for name, (sun, lamps, bloom, brightness) in {
            "day": (.7, 3, .3, 1.295), "sunset": (.4, 3, .15, .81),
            "night": (.15, 4, .28, 1.05), "cloudy": (.3, 4, .88, .63),
        }.items():
            entry = published["lightingScenarios"][name]
            self.assertNotIn("characterFill", entry)
            self.assertNotIn("irradianceIntensity", entry)
            self.assertEqual(entry["mainLight"]["intensity"], sun)
            self.assertAlmostEqual(sum(x*x for x in entry["mainLight"]["direction"]), 1)
            self.assertNotIn("colorTemperature", entry["mainLight"])
            interior = entry["interiorLights"]
            self.assertEqual(sum(item["enabled"] for item in interior), lamps)
            self.assertTrue(all(item["falloff"] == "inverse-square"
                                for item in interior if item["enabled"]))
            self.assertEqual(len(interior), 37)
            selectors.add(frozenset(item["id"] for item in interior))
            post = entry["renderSettings"]
            self.assertAlmostEqual(post["bloomThreshold"], 1.1 ** 2)
            self.assertEqual(post["bloomStrength"], 2 * bloom)
            self.assertEqual(post["saturation"], 1)
            self.assertEqual(post["vibrance"], {"day": 1.42, "sunset": .95, "night": 1.2, "cloudy": 0}[name])
            self.assertEqual(post["contrast"], 1)
            self.assertEqual(entry["sky"]["cloudLighting"], 1)
            self.assertEqual(entry["sky"]["cloudBankHeight"], inputs["skyViews"][name.title()]["cloudBankHeight"])
            self.assertAlmostEqual(2 ** post["exposure"], brightness)
            self.assertEqual(post["shadowDistance"], 10)
        self.assertEqual(len(selectors), 1)

    def test_duplicate_json_member_is_rejected_before_publication(self):
        self.source.write_text('{"schemaVersion":1,"schemaVersion":1}', encoding="utf-8")
        self.preset.write_text('{"schemaVersion":1}', encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "repeated profile key"):
            publish(self.source, self.preset, self.destination)
        self.assertFalse(self.destination.exists())

    def test_anisotropy_keeps_per_rule_strand_and_ramp(self):
        for i, rule in enumerate(self.material["rules"][1:]):
            rule["hair"] = {"strength": .8, "power": 64, "strandShift": .04 * i, "rampRow": i}
        self.profile["materials"]["hair"]["hair"] = {"power": 108, "strength": .24}
        self.run_profile()
        rules = json.loads((self.destination / "material.json").read_bytes())["rules"]
        for i, row in enumerate(rules[1:]):
            self.assertEqual(row["hair"], {"strength": .24, "power": 108, "strandShift": .04 * i,
                                            "rampRow": i})
            self.assertEqual(row["angelRing"]["strength"], .4)
        self.assertNotIn("hair", rules[0])

    def test_reject_unknown_or_invalid_without_partial_files(self):
        baseline = deepcopy(self.profile)
        for section, data in [
                ("skyViews", {"Missing": {}}), ("skyViews", {"Clear": {"seed": True}}),
                ("lightingScenarios", {"noon": {"sky": {"replaceNodes": []}}}),
                ("lightingScenarios", {"noon": {"mainLight": {"itensity": 4}}}),
                ("lightingScenarios", {"noon": {"interiorLights": [{"id": "C"}]}}),
                ("lightingScenarios", {"noon": {"interiorLights": [{"id": "A"}]*2}}),
                ("lightingScenarios", {"noon": {"irradianceIntensity": 17}}),
                ("materials", {"skin": self.profile["materials"]["hair"]}),
                ("materials", {"hair": {"hair": {"power": .2}}}),
                ("materials", {"hair": {"material": {"guid": "bad"}}}), ("story", ["altered"])]:
            self.profile = dict(baseline, **{section: data})
            with self.subTest(section=section, data=data), self.assertRaises(ValueError):
                self.run_profile()
            self.assertFalse(self.destination.exists())

    def test_reject_sibling_escape_and_duplicates(self):
        self.runtime["materialProfiles"] = "../foreign.json"
        with self.assertRaises(ValueError):
            self.run_profile()
        self.runtime["materialProfiles"] = "material.json"
        self.sky["entries"].append(deepcopy(self.sky["entries"][0]))
        with self.assertRaises(ValueError):
            self.run_profile()
        self.assertFalse(self.destination.exists())

    def test_lighting_without_material_overrides_keeps_profiles(self):
        del self.profile["materials"]
        self.profile["lightingScenarios"]["noon"]["characterFill"] = {
            "direction": [.4, -.2, .6], "intensity": .8, "color": [.7, .9, 1.]}
        self.run_profile()
        self.assertEqual(json.loads((self.destination / "material.json").read_bytes()), self.material)
        merged = json.loads((self.destination / self.source.name).read_bytes())
        self.assertEqual(merged["lightingScenarios"]["noon"]["characterFill"]["intensity"], .8)

    def test_invalid_light_is_not_silently_dropped(self):
        noon = self.profile["lightingScenarios"]["noon"]
        for patch in ({"sky": {"color": [1, 1, 1.1]}}, {"mainLight": {"intensitty": 2}},
                      {"interiorLights": [{"id": "A", "nodeId": "redirect"}]}):
            self.profile["lightingScenarios"]["noon"] = dict(noon, **patch)
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                self.run_profile()
            self.assertFalse(self.destination.exists())
