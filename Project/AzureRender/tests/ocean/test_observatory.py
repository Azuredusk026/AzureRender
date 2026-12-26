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
            above, below = component(self.surface), component(self.dive)
            if name == "sky":
                direction = below["data"]["sunDirection"]
                self.assertAlmostEqual(math.hypot(*direction), 1., places=6)
                self.assertAlmostEqual(direction[1], math.sin(math.radians(26)), places=6)
                self.assertTrue(below["data"]["driveDirectionalLight"])
            self.assertEqual(above, below)

    def test_rig_and_assets_are_local_to_the_project(self):
        nodes = {n["id"]: n for n in self.dive["nodes"]}
        self.assertEqual(len(nodes), len(self.dive["nodes"]))
        script = nodes["camera"]["components"]["azure.script"]["data"]["asset"]
        paths = [r["asset"] for r in self.dive["resources"]] + [script]
        paths += ["assets:/ocean.azurelevel", "assets:/underwater.azurelevel"]
        paths += ["assets:/ocean-motion.json", "assets:/school.lua"]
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
        self.assertEqual(line["links"], [f"chain-{i:02d}" for i in range(1, 46)])
        self.assertEqual(set(line["links"]), {n for n in nodes if n.startswith("chain-")})
        self.assertAlmostEqual(line["lengthMeters"]/len(line["links"]), .24)
        self.assertGreater(line["dynamics"]["acceleration"], 0.)
        self.assertGreater(line["dynamics"]["dampingPerSecond"], 0.)
        for link in line["links"]:
            self.assertEqual(nodes[link]["resourceId"], "link-mesh")

    def test_framing_matches_initial_camera_and_heave(self):
        nodes = {n["id"]: n["components"] for n in self.dive["nodes"]}
        view = nodes["camera"]
        self.assertEqual(view["azure.script"]["data"]["asset"], "assets:/dive.lua")
        script = (PROJECT / "assets/dive.lua").read_text(encoding="utf8")
        first = script.split("local keys = {", 1)[1].split("{", 1)[1].split("}", 1)[0]
        t, x, y, z, tx, ty, tz, fov = map(float, first.split(","))
        self.assertEqual(t, 0.)
        height = nodes["navigation-buoy"]["azure.transform"]["data"]["translation"][1]
        y += .12 * height
        ty += .52 * height
        transform = view["azure.transform"]["data"]
        self.assertAlmostEqual(math.dist(transform["translation"], [x, y, z]), 0.)
        self.assertEqual(view["azure.camera"]["data"]["fieldOfView"], fov)
        pitch, yaw, roll = map(math.radians, transform["rotation"])
        forward = [-math.sin(yaw), -math.sin(pitch)*math.cos(yaw), -math.cos(pitch)*math.cos(yaw)]
        length = math.dist([x, y, z], [tx, ty, tz])
        self.assertAlmostEqual(math.dist(forward, [(tx-x)/length, (ty-y)/length, (tz-z)/length]), 0.)
        self.assertAlmostEqual(roll, math.atan2(-math.sin(pitch)*math.sin(yaw), math.cos(pitch)))

    def test_animated_models_and_staggered_phases(self):
        models = {r["id"]: r["asset"] for r in self.dive["resources"]}
        self.assertEqual(models["meadow"], "assets:/meadow.gltf")
        graph = load("assets/ocean-motion.json")
        self.assertEqual(graph["initial"], "cycle")
        self.assertEqual(graph["states"], [dict(name="cycle", clip=0)])
        self.assertEqual(graph["transitions"], [])
        actors = {n["id"]: n for n in self.dive["nodes"] if "azure.animator" in n["components"]}
        self.assertEqual(actors["meadow"]["resourceId"], "meadow")
        self.assertEqual(len(actors), 19)
        for node in actors.values():
            animator = node["components"]["azure.animator"]["data"]
            self.assertEqual(animator["asset"], "assets:/ocean-motion.json")
            self.assertEqual(animator["state"], graph["initial"])
            self.assertIn(node["resourceId"], models)
        self.assertFalse(any("azure.animator" in n["components"] for n in self.surface["nodes"]))
        self.assertEqual(models["yellowtail"], "assets:/yellowtail.gltf")
        scripts = {n["id"]: n["components"]["azure.script"]["data"]["asset"]
                   for n in self.dive["nodes"] if "azure.script" in n["components"]}
        self.assertEqual(scripts, dict(camera="assets:/dive.lua", station="assets:/school.lua"))
        phases, positions, sizes = set(), set(), set()
        for i in range(1, 19):
            fish = actors[f"fusilier-{i:02d}"]
            self.assertEqual(fish["resourceId"], "yellowtail")
            scale = fish["components"]["azure.transform"]["data"]["scale"]
            self.assertEqual(scale, [scale[0]] * 3)
            self.assertTrue(.7 < scale[0] < 1.2)
            sizes.add(scale[0])
            phase = fish["components"]["azure.animator"]["data"]["startTime"]
            self.assertTrue(0. <= phase < .52)
            phases.add(phase)
            positions.add(tuple(fish["components"]["azure.transform"]["data"]["translation"]))
        self.assertEqual((len(phases), len(positions), len(sizes)), (18, 18, 18))

    def test_marker_calibration_keeps_default_and_shallow_water_separate(self):
        import numpy as np
        from check_water import marker_extinction
        water = next(n for n in self.dive["nodes"] if n["id"] == "ocean")
        data = water["components"]["azure.water-medium"]["data"]
        neutral = marker_extinction({}, "markers")
        shallow = marker_extinction(data, "lagoon")
        np.testing.assert_allclose(neutral, [.28, .10, .055])
        np.testing.assert_allclose(shallow, [.167, .081, .051])
        self.assertTrue(.07 < math.exp(-15.*shallow[0]) < .09)
        with self.assertRaises(ValueError):
            marker_extinction(data, "markers")
        with self.assertRaises(ValueError):
            marker_extinction({}, "lagoon")
        for invalid in ([.05, .03], [.09, -.1, .05], [.05, .05, float("nan")]):
            with self.assertRaises(ValueError):
                marker_extinction(dict(data, absorptionPerMeter=invalid), "lagoon")

    def test_medium_shares_the_selected_surface(self):
        self.assertIn("environment.water-medium", self.dive["renderSettings"]["featureIds"])
        ocean = next(n for n in self.dive["nodes"] if n["id"] == "ocean")
        medium = ocean["components"]["azure.water-medium"]["data"]
        self.assertTrue(medium["enabled"] and medium["boundedByOcean"])
        self.assertAlmostEqual(medium["refractiveIndex"], 1.333)
        self.assertAlmostEqual(medium["windowSlopeScale"], .795)
        for i, sigma in enumerate((.167, .081, .051)):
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

    def test_detail_controls_are_independent(self):
        import copy
        from capture_variants import change, GUIDES

        def medium(level):
            return next(n for n in level["nodes"] if n["id"] == "ocean")["components"]["azure.water-medium"]["data"]

        original = medium(self.dive)
        self.assertLess(original["driftMetersPerSecond"][1], 0.)
        self.assertGreater(original["causticDepthMeters"], 1.)
        for variant, keys in (("caustics", ("causticStrength",)), ("snow", ("snowDensity",)),
                              ("silt", ("volumeDensity",)), ("lens", ("wideGlow", "vignette", "defocusPixels"))):
            case = copy.deepcopy(self.dive)
            change(case, variant)
            for key in keys:
                self.assertGreater(original[key], 0.)
                self.assertEqual(medium(case)[key], 0.)
                medium(case)[key] = original[key]
            self.assertEqual(case, self.dive)
        for name, number in GUIDES.items():
            case = copy.deepcopy(self.dive)
            change(case, name)
            self.assertEqual(medium(case).pop("diagnostic"), number)
            self.assertEqual(case, self.dive)

    def test_hidden_links_preserve_the_simulation(self):
        from capture_variants import change

        expected = load("assets/underwater.azurelevel")
        links = [n for n in expected["nodes"] if n.get("resourceId") == "link-mesh"]
        self.assertEqual(len(links), 45)
        for node in links:
            node.pop("resourceId")
        change(self.dive, "no-links")
        self.assertEqual(self.dive, expected)
        with self.assertRaises(ValueError):
            change(self.dive, "no-links")

    def test_habitat_controls_change_only_the_target(self):
        import copy
        from capture_variants import change

        for mode, model, count in (("school", "yellowtail", 18), ("meadow", "meadow", 1)):
            expected = copy.deepcopy(self.dive)
            expected["nodes"] = [n for n in expected["nodes"] if n.get("resourceId") != model]
            if mode == "school":
                station = next(n for n in expected["nodes"] if n["id"] == "station")
                del station["components"]["azure.script"]
            case = copy.deepcopy(self.dive)
            change(case, mode)
            self.assertEqual(len(case["nodes"]), len(self.dive["nodes"])-count)
            self.assertEqual(case, expected)
        case = copy.deepcopy(self.dive)
        change(case, "contact")
        node = next(n for n in case["nodes"] if n["id"] == "ocean")
        contact = node["components"]["azure.ocean-surface"]["data"]
        self.assertEqual(contact["contactFoamStrength"], 0.)
        source = next(n for n in self.dive["nodes"] if n["id"] == "ocean")
        contact["contactFoamStrength"] = source["components"]["azure.ocean-surface"]["data"]["contactFoamStrength"]
        self.assertGreater(contact["contactFoamStrength"], 0.)
        self.assertEqual(case, self.dive)

    def test_pause_goes_through_game_ui(self):
        from check_motion import FRAMES, STOP, RESUME, switch_script
        steps = switch_script()["steps"]
        buttons = [i for i,step in enumerate(steps) if step["op"]=="input"]
        self.assertEqual(len(buttons),2)
        for i,target in zip(buttons,(STOP,RESUME)):
            self.assertEqual(steps[i-1]["name"],"engine.frameCount")
            self.assertEqual(steps[i-1]["equals"],target-1)
            self.assertEqual(steps[i],dict(op="input",domain="game-ui",event=dict(action="click",target="clock")))
        self.assertEqual([s["label"] for s in steps if s["op"]=="screenshot"],
                         [f"view-{i:04d}" for i in FRAMES])

    def test_caustic_chart_remains_fixed_in_world_space(self):
        import numpy as np
        from check_motion import check_shift
        sample = np.random.default_rng(170023).integers(0, 160, (540, 960, 3), dtype=np.uint8)
        right = np.roll(sample, -90, axis=1)
        self.assertEqual(check_shift(sample, right)["aligned"], 0.)
        for invalid in (sample, np.roll(sample, -89, axis=1), np.roll(sample, 90, axis=1)):
            with self.assertRaises(ValueError):
                check_shift(sample, invalid)

    def test_particle_motion_rejects_a_screen_overlay_and_single_plane(self):
        import numpy as np
        from check_motion import parallax
        left = np.zeros((540,960,3),dtype=np.uint8)
        right = np.zeros_like(left)
        for i in range(32):
            left[20+10*i,500] = 100
            right[20+10*i,500-(11 if i<16 else 26)] = 100
        self.assertEqual(parallax(left,right)["forward"],32)
        for image in (left, np.roll(left,-12,axis=1), np.roll(left,18,axis=1)):
            with self.assertRaises(ValueError):
                parallax(left,image)
