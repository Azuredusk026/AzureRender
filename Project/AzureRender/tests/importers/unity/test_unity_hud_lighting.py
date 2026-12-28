import json
from pathlib import Path
import sys
import tempfile
import unittest

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_source import write_json


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


class ResidentHudTests(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.package = Path(root.name)
        assets = self.package / "assets"
        assets.mkdir()
        self.options = {"residentLighting": ["day", "night"]}
        self.mount = {"table": "assets:/canvas.azluadata"}
        self.table = assets / "canvas.azluadata"
        items = [{"op": "lighting", "value": name} for name in ("day", "night")]
        write_json(self.table, {"schemaVersion": 1, "value": {"menus": [{"items": items}], "other": 25}})
        variants = []
        self.groups = [{"variants": variants}]
        self.levels = {}
        for i, name in enumerate(("day", "night")):
            project = "night.azureproject" if i else "project.azureproject"
            uri = "assets:/night.azurelevel" if i else "assets:/scene.azurelevel"
            variants.append({"name": name, "level": uri, "project": project})
            write_json(self.package / project, {"id": "A", "startupScene": uri, "runtime": {"input": {"ui": []}}})
            self.levels[uri] = {
                "nodes": [{"id": "canvas", "components": {"azure.script": {"data": {"asset": "assets:/ui.lua"}}}},
                          {"id": "floor", "resourceId": "model",
                           "components": {"azure.renderable": {"data": {"visible": True}}}}],
                "resources": [{"id": "model", "asset": name + ".gltf"}],
                "lightmapScenarios": self.groups,
                "lightingScenario": {"preset": name, "sky": {}, "mainLight": {}}}

    def publish(self):
        from unity_ui_lighting import publish_lighting
        return publish_lighting(self.package, self.groups, self.levels, self.options, self.mount)

    def test_primary_switches_in_place_and_original_bakes_stay_addressable(self):
        result = self.publish()
        primary = read(self.package / "project.azureproject")
        self.assertEqual(primary["runtime"]["input"], {"ui": []})
        self.assertEqual(primary["startupScene"], "assets:/lighting-hud.azurelevel")
        self.assertEqual(result["level"], primary["startupScene"])
        level = read(self.package / "assets/lighting-hud.azurelevel")
        selector = level["lightingVariants"]["selector"]
        self.assertEqual(len(level["lightingVariants"]["entries"]), 2)
        nodes = {n["id"]: n for n in level["nodes"]}
        self.assertNotIn("azure.script", nodes[selector]["components"])
        self.assertIn("azure.script", nodes["canvas"]["components"])
        view = read(self.table)["value"]
        self.assertEqual(view["other"], 25)
        self.assertEqual(view["lighting"]["selector"], selector)
        self.assertEqual(view["lighting"]["targets"]["night"]["index"], 1)
        for item in self.groups[0]["variants"]:
            descriptor = read(self.package / item["project"])
            self.assertEqual(descriptor["startupScene"], item["level"])
            self.assertNotIn("lightingVariants", self.levels[item["level"]])
        self.assertEqual(self.publish(), result)
        self.assertEqual(read(self.package / "assets/lighting-hud.azurelevel"), level)

    def test_refuses_ambiguous_or_unbound_presets_and_unrelated_descriptors(self):
        self.options["residentLighting"] = ["day", "day"]
        with self.assertRaises(ValueError):
            self.publish()
        self.options["residentLighting"] = ["day", "missing"]
        with self.assertRaises(ValueError):
            self.publish()
        self.options["residentLighting"] = ["day", "night"]
        self.groups[0]["variants"][1]["project"] = "../foreign.azureproject"
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse((self.package / "assets/lighting-hud.azurelevel").exists())

    def test_disabled_keeps_single_level_packages_unchanged(self):
        self.options = None
        self.assertIsNone(self.publish())
        self.assertEqual(read(self.package / "project.azureproject")["startupScene"], "assets:/scene.azurelevel")

    def test_resident_light_receivers_do_not_change_source_bakes_or_spot_geometry(self):
        for level in self.levels.values():
            level["lights"] = [{"id": "desk", "nodeId": "floor", "shape": {"type": "spot", "outerCone": 1.4}},
                               {"id": "rim", "nodeId": "canvas"}, {"id": "sun", "nodeId": "floor"}]
        self.options["residentLightReceivers"] = {"desk": "surfaces", "rim": "characters"}
        self.publish()
        path = self.package / "assets/lighting-hud.azurelevel"
        desk, rim, sun = read(path)["lights"]
        self.assertEqual(desk["shape"], {"type": "spot", "outerCone": 1.4, "receivers": {
            "schemaVersion": 1, "surfaces": True, "characters": False}})
        self.assertEqual(rim["shape"]["receivers"], {
            "schemaVersion": 1, "surfaces": False, "characters": True})
        self.assertNotIn("shape", sun)
        for level in self.levels.values():
            self.assertNotIn("receivers", level["lights"][0]["shape"])
        del self.options["residentLightReceivers"]
        self.publish()
        self.assertEqual(read(path)["lights"], self.levels["assets:/scene.azurelevel"]["lights"])

    def test_reject_unknown_or_ambiguous_receivers_before_writing(self):
        for level in self.levels.values():
            level["lights"] = [{"id": "desk", "nodeId": "floor"}]
        for spec in (["desk"], {"missing": "characters"}, {"desk": True}, {"desk": "unknown"}):
            self.options["residentLightReceivers"] = spec
            with self.subTest(spec=spec), self.assertRaises(ValueError):
                self.publish()
        for level in self.levels.values():
            level["lights"].append({"id": "desk", "nodeId": "canvas"})
        self.options["residentLightReceivers"] = {"desk": "surfaces"}
        with self.assertRaises(ValueError):
            self.publish()
        self.assertFalse((self.package / "assets/lighting-hud.azurelevel").exists())
        self.assertEqual(read(self.package / "project.azureproject")["startupScene"], "assets:/scene.azurelevel")

    def test_compaction_keeps_non_ui_nodes_and_referenced_paths_in_original_bakes(self):
        self.options["compactCanvas"] = True
        for bake in self.levels.values():
            bake["nodes"][0]["components"]["azure.game-ui"] = {"data": {}}
            bake["nodes"].extend([
                {"id": "layout", "parentId": "canvas", "components": {"azure.transform": {}}},
                {"id": "image", "parentId": "layout", "components": {"azure.transform": {}}},
                {"id": "anchor", "parentId": "canvas", "components": {"azure.transform": {}}},
                {"id": "spatial", "parentId": "anchor", "components": {"azure.audio-source": {}}},
                {"id": "tip", "parentId": "canvas", "components": {"azure.transform": {}}}])
            bake["lights"] = [{"id": "lamp", "nodeId": "tip"}]
        result = self.publish()
        self.assertEqual(result["collapsedTransforms"], 2)
        level = read(self.package / "assets/lighting-hud.azurelevel")
        ids = {row["id"] for row in level["nodes"]}
        self.assertTrue({"canvas", "anchor", "spatial", "tip"} <= ids)
        self.assertFalse({"layout", "image"} & ids)
        self.assertEqual(len(self.levels["assets:/scene.azurelevel"]["nodes"]), 7)

    def test_only_unreachable_hidden_draws_can_be_omitted(self):
        self.options["compactStatic"] = True
        table = read(self.table)
        table["value"]["outfits"] = {"skin": {"nodes": ["alternate"]}}
        write_json(self.table, table)
        for bake in self.levels.values():
            bake["nodes"][0]["components"]["azure.script"]["data"]["asset"] = "assets:/unity-controls.lua"
            for key in ("extra", "alternate", "evening"):
                enabled = key == "evening" and bake["lightingScenario"]["preset"] == "night"
                bake["nodes"].append({"id": key, "resourceId": key, "components": {
                    "azure.renderable": {"data": {"visible": enabled}}}})
                bake["resources"].append({"id": key, "asset": key+".gltf"})
        result = self.publish()
        self.assertEqual(result["inactiveDraws"], 1)
        doc = read(self.package / "assets/lighting-hud.azurelevel")
        for group in ("nodes", "resources"):
            ids = {r["id"] for r in doc[group]}
            self.assertTrue({"alternate", "evening"} <= ids)
            self.assertNotIn("extra", ids)
        self.assertEqual(len(self.levels["assets:/scene.azurelevel"]["nodes"]), 5)


if __name__ == "__main__":
    unittest.main()
