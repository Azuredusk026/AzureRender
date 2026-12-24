"""共享工程中两关的资产和环境契约。"""
import json
import math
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

    def test_beam_and_coaxial_view_share_the_emitter(self):
        from capture_variants import coaxial_view

        stations = {n["id"]: n["components"] for n in self.dive["nodes"]}
        lamp, = [light for light in self.dive["lights"] if light["shape"]["type"] == "spot"]
        self.assertEqual(lamp["nodeId"], "searchlight")
        self.assertGreater(lamp["intensity"], 0)
        self.assertLess(lamp["shape"]["innerCone"], lamp["shape"]["outerCone"])
        self.assertTrue(stations["searchlight"]["azure.object-shadow"]["data"]["enabled"])
        origin = stations["searchlight"]["azure.transform"]["data"]["translation"]
        self.assertEqual(origin, [-2.4,-7.8,-1.6])
        medium = stations["ocean"]["azure.water-medium"]["data"]
        self.assertTrue(medium["volumeShadows"] and medium["spotScatter"] > 0 and medium["sunScatter"] > 0)
        self.assertEqual(medium["lightSteps"], 16)
        eye, axis = coaxial_view(self.dive)
        self.assertAlmostEqual(math.dist(eye, origin), .65)
        self.assertAlmostEqual(math.dist(eye-.65*axis, origin), 0)
        self.assertNotIn("azure.script", stations["camera"])
        for key in ("camera", "searchlight"):
            angles = stations[key]["azure.transform"]["data"]["rotation"]
            x, y = map(math.radians, angles[:2])
            forward = [-math.sin(y), -math.sin(x)*math.cos(y), -math.cos(x)*math.cos(y)]
            self.assertAlmostEqual(math.dist(forward, axis), 0)
