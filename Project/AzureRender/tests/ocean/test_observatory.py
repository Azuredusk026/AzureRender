"""共享工程中两关的资产和环境契约。"""
import json
from pathlib import Path
import unittest


PROJECT = Path(__file__).resolve().parents[2] / "projects/OceanCloudsMesh"


def load(name):
    return json.loads((PROJECT / name).read_bytes())


class ObservatoryTests(unittest.TestCase):
    def setUp(self):
        self.project = load("project.azureproject")
        self.surface = load("assets/ocean.azurelevel")
        self.dive = load("assets/underwater.azurelevel")

    def test_surface_is_default_and_keeps_its_resources(self):
        self.assertEqual(self.project["startupScene"], "assets:/ocean.azurelevel")
        self.assertEqual(len(self.surface["resources"]), 1)
        buoy = self.surface["resources"][0]
        self.assertEqual(buoy["asset"], "assets:/navigation-buoy.gltf")
        self.assertIn(buoy, self.dive["resources"])
        self.assertNotIn("environment.water-medium", self.surface["renderSettings"]["featureIds"])
        self.assertEqual(self.surface["lights"][0], self.dive["lights"][0])
        for name, kind in (("sky", "atmosphere"), ("ocean", "ocean-surface"), ("clouds", "volumetric-cloud")):
            def component(scene):
                node = next(n for n in scene["nodes"] if n["id"] == name)
                return node["components"]["azure." + kind]
            self.assertEqual(component(self.surface), component(self.dive))

    def test_rig_and_assets_are_local_to_the_project(self):
        nodes = {n["id"]: n for n in self.dive["nodes"]}
        self.assertEqual(len(nodes), len(self.dive["nodes"]))
        script = nodes["camera"]["components"]["azure.script"]["data"]["asset"]
        paths = [r["asset"] for r in self.dive["resources"]] + [script]
        paths += ["assets:/ocean.azurelevel", "assets:/underwater.azurelevel"]
        ids = set()
        for ref in paths:
            self.assertTrue(ref.startswith("assets:/"))
            path = "assets/" + ref.removeprefix("assets:/")
            self.assertTrue((PROJECT / path).is_file())
            ids.add(load(path + ".azmeta")["id"])
        self.assertEqual(len(ids), len(paths))
        systems = {s["id"]: s["config"] for s in self.project["runtime"]["systems"]}
        self.assertLess(list(systems).index("ocean-buoyancy"), list(systems).index("tether"))
        line, = systems["tether"]["lines"]
        self.assertIn(line["start"]["node"], systems["ocean-buoyancy"]["bodies"])
        self.assertEqual(line["end"]["node"], line["whenNode"])
        self.assertNotIn(line["whenNode"], {n["id"] for n in self.surface["nodes"]})
        self.assertEqual(len(line["links"]), 37)
        self.assertEqual(len(set(line["links"])), 37)
        for link in line["links"]:
            self.assertEqual(nodes[link]["resourceId"], "link-mesh")

    def test_medium_shares_the_selected_surface(self):
        self.assertIn("environment.water-medium", self.dive["renderSettings"]["featureIds"])
        ocean = next(n for n in self.dive["nodes"] if n["id"] == "ocean")
        medium = ocean["components"]["azure.water-medium"]["data"]
        self.assertTrue(medium["enabled"] and medium["boundedByOcean"])
        self.assertAlmostEqual(medium["refractiveIndex"], 1.333)
        for i, sigma in enumerate((.28, .10, .055)):
            self.assertAlmostEqual(medium["absorptionPerMeter"][i] + medium["scatteringPerMeter"][i], sigma)
