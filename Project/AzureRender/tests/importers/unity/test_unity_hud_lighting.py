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

    def test_independent_view_preserves_hidden_renderers_and_baked_slots(self):
        self.options.update(compactStatic=True, skyViews={
            "schemaVersion": 1, "selector": "sky", "initial": "dry",
            "entries": [{"name": "wet", "activeSubtrees": [["World", "Exterior"]],
                         "sky": {"particleKind": 1, "particleDensity": .4, "wind": -.25, "seed": 71}},
                        {"name": "dry", "sky": {}}]})
        for bake in self.levels.values():
            bake["nodes"][0]["components"]["azure.script"]["data"]["asset"] = "assets:/unity-controls.lua"
            bake["nodes"].extend([{"id": "root", "name": "World", "components": {}},
                                  {"id": "parent", "name": "Exterior", "parentId": "root", "components": {}}])
            for key in ("tree", "bird", "other"):
                bake["nodes"].append({"id": key, "parentId": "parent" if key != "other" else "root",
                                      "resourceId": key, "components": {
                    "azure.renderable": {"data": {"visible": False}}}})
                bake["resources"].append({"id": key, "asset": key + ".gltf"})
        result = self.publish()
        self.assertEqual(result["inactiveDraws"], 1)
        doc = read(self.package / "assets/lighting-hud.azurelevel")
        controls = read(self.table)["value"]["skyViews"]
        self.assertEqual(controls, {"selector": "sky", "targets": {"wet": 0, "dry": 1}, "initial": 1})
        self.assertNotEqual(doc["lightingVariants"]["selector"], "sky")
        nodes = {n["id"]: n for n in doc["nodes"]}
        self.assertEqual(nodes["sky"]["components"]["azure.lighting-selector"]["data"], {"index": 1})
        self.assertNotIn("other", nodes)
        wet, dry = doc["lightingVariants"]["skyViews"]["entries"]
        self.assertEqual(wet["activeNodes"], ["bird", "tree"])
        self.assertEqual(wet["sky"]["wind"], -.25)
        self.assertEqual(dry["sky"], {})
        self.assertTrue(all("lightingVariants" not in bake for bake in self.levels.values()))

    def test_window_catalog_compiles_in_declared_order(self):
        from unity_window_views import install_sky_views
        import copy
        profile = read(TOOLS / "profiles/roomscene_window_views.json")
        doc = {"nodes": [{"id": "anchor", "name": "WindowView"}],
               "lightingVariants": {"selector": "time", "entries": [{"activeNodes": ["floor"]}]}}
        for row in profile["entries"]:
            for root, *parts in row.get("activeSubtrees", []):
                self.assertEqual(root, "WindowView")
                parent = "anchor"
                for name in parts:
                    key = parent + "/" + name
                    doc["nodes"].append({"id": key, "name": name, "parentId": parent})
                    parent = key
                doc["nodes"].append({"id": parent + "-draw", "name": "draw", "parentId": parent,
                                     "resourceId": "scene", "components": {"azure.renderable": {}}})
        table = install_sky_views(doc, profile)
        self.assertEqual(len(table["targets"]), 29)
        self.assertEqual(table["initial"], 11)
        self.assertEqual(list(table["targets"]), [r["name"] for r in profile["entries"]])
        self.assertEqual({i["sky"].get("particleKind", 0) for i in profile["entries"]}, set(range(7)))
        for choice, entry in zip(profile["entries"], doc["lightingVariants"]["skyViews"]["entries"]):
            self.assertEqual(len(entry["activeNodes"]), len(choice.get("activeSubtrees", [])))
        before = copy.deepcopy(doc)
        with self.assertRaises(ValueError):
            install_sky_views(doc, profile)
        self.assertEqual(doc, before)

    def test_recover_only_static_window_leaves_from_independent_bakes(self):
        from copy import deepcopy
        from unity_window_views import restore_sky_views
        root = {"id": "root", "name": "Exterior", "components": {}}
        spec = {"schemaVersion": 1, "selector": "window", "initial": "none", "entries": [
            {"name": "tree", "sky": {}, "activeSubtrees": [["Exterior", "Crown"]]},
            {"name": "none", "sky": {}}]}
        compact = {"nodes": [root], "resources": [], "uiMounts": [{"id": "current"}],
                   "lightingVariants": {"selector": "time", "entries": [{"activeNodes": []}]}}
        full = deepcopy(compact)
        full["uiMounts"] = [{"id": "other"}]
        for key in ("Crown", "Other"):
            full["nodes"].append({"id": key, "parentId": "root", "name": key, "resourceId": key,
                                  "components": {"azure.renderable": {"data": {"visible": False}}}})
            full["resources"].append({"id": key, "asset": key + ".gltf"})
        before = deepcopy(full)
        for problem in ("active", "actor", "parent", "resource", "absent"):
            trial, source = deepcopy(compact), deepcopy(full)
            if problem == "active":
                source["nodes"][1]["components"]["azure.renderable"]["data"]["visible"] = True
            if problem == "actor":
                source["nodes"][1]["components"]["azure.animator"] = {}
            if problem == "parent":
                source["nodes"][0]["components"]["azure.transform"] = {}
            if problem == "resource":
                trial["resources"].append({"id": "Crown", "asset": "different.gltf"})
            if problem == "absent":
                source["resources"] = []
            previous = deepcopy(trial)
            with self.assertRaises(ValueError):
                restore_sky_views(trial, spec, source)
            self.assertEqual(trial, previous)
        controls = restore_sky_views(compact, spec, full)
        self.assertEqual(controls["initial"], 1)
        self.assertEqual(full, before)
        self.assertEqual([n["id"] for n in compact["nodes"]], ["root", "Crown", "window"])
        self.assertEqual(compact["resources"], [{"id": "Crown", "asset": "Crown.gltf"}])
        self.assertEqual(compact["uiMounts"], [{"id": "current"}])

    def test_invalid_views_are_rejected_before_publication(self):
        from copy import deepcopy
        from unity_window_views import install_sky_views
        doc = {"nodes": [{"id": "floor", "resourceId": "model", "components": {"azure.renderable": {}}}],
               "lightingVariants": {"selector": "time", "entries": [{"activeNodes": ["floor"]}]}}
        before = deepcopy(doc)
        for error in ({"name": "dry"}, {"activeNodes": ["floor"]}, {"activeNodes": ["missing"]},
                      {"activeSubtrees": [["missing"]]}, {"sky": {"cloudSoftness": 0}},
                      {"sky": {"particleKind": 7}}, {"sky": {"particleKind": 2.5}}, {"sky": {"wind": 3}},
                      {"sky": {"particleSpeed": True}}, {"sky": {"zenithColor": [0, 1]}},
                      {"sky": {"cityLights": float("nan")}}, {"sky": {"seed": 4096}},
                      {"sky": {"unknown": 0}}, {"sky": {"intensity": 1}}, {"enabled": True}):
            profile = {"schemaVersion": 1, "selector": "window", "initial": "dry",
                       "entries": [{"name": "dry", "sky": {}}, {"name": "wet", "sky": {}, **error}]}
            with self.subTest(error=error), self.assertRaises(ValueError):
                install_sky_views(doc, profile)
            self.assertEqual(before, doc)


if __name__ == "__main__":
    unittest.main()
