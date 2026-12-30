"""Independent lightmap groups, time roots, native atmosphere and volume control."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from test_unity_light_sources import block, lamp, node, ref
from compile import Compiler
from unity_source import Project
from unity_scenarios import scenario_lighting


CORE = "Unity.RenderPipelines.Core.Runtime::UnityEngine.Rendering."


def color(r, g, b):
    return {"r": r, "g": g, "b": b, "a": 1}


def control(x):
    return {"m_OverrideState": 1, "m_Value": x}


class PublishedLightmapCatalogs(unittest.TestCase):
    def test_relink_profile_and_bake_copies_by_asset_and_fileid(self):
        from augment_package import _relink_lightmaps

        def group(path, file_id):
            return {"source": path, "fileID": file_id, "name": "Sky",
                    "variants": [{"name": "a", "irradianceVolume": {"asset": "assets:/grid.aziv"}}]}

        a, b, c = group("A.asset", "1"), group("A.asset", "2"), group("B.asset", "1")
        component = {"fileID": "20", "lightmapScenario": dict(b, variants=[])}
        report = {"lightmapScenarios": [a, b, c], "environment": [component, {"fileID": "21"}]}
        level = {"lightmapScenarios": [dict(c, variants=[]), dict(a, variants=[])]}
        unrelated = {"lights": []}
        _relink_lightmaps(report, [level, unrelated])
        self.assertIs(component["lightmapScenario"], b)
        self.assertIs(level["lightmapScenarios"][0], c)
        self.assertIs(level["lightmapScenarios"][1], a)
        self.assertNotIn("lightmapScenarios", unrelated)
        self.assertEqual(component["fileID"], "20")

    def test_relink_rejects_orphans_and_duplicate_owners(self):
        from augment_package import _relink_lightmaps
        a = {"source": "Sky.asset", "fileID": "1"}
        with self.assertRaisesRegex(ValueError, "lightmap"):
            _relink_lightmaps({"lightmapScenarios": [a, dict(a)]}, [])
        with self.assertRaisesRegex(ValueError, "lightmap"):
            _relink_lightmaps({"lightmapScenarios": [a]}, [{"lightmapScenarios": [dict(a, fileID="2")]}])


class SourceScenarios(unittest.TestCase):
    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="authored-lighting-")
        self.addCleanup(area.cleanup)
        root = Path(area.name)
        (root / "Assets").mkdir()
        scene = root / "Assets/Studio.unity"
        data = node(1) + node(2, 1, False) + node(3, 1) + node(4, 2) + node(5, 3)
        data += lamp(21, 4) + lamp(22, 5) + node(6, 2) + lamp(23, 6, 2, m_Range=9)
        data += block(30, "MonoBehaviour", m_GameObject=ref(2), sharedProfile=ref(31),
                      m_EditorClassIdentifier=CORE + "Volume", weight=1, isGlobal=1)
        data += block(31, "MonoBehaviour", m_EditorClassIdentifier=CORE + "VolumeProfile", components=[ref(32)])
        data += block(32, "MonoBehaviour", m_EditorClassIdentifier="Assembly-CSharp::Beautify.Universal.Beautify",
                      active=1, brightness=control(.5), contrast=control(1.2), bloomIntensity=control(.18),
                      bloomThreshold=control(.92), bloomWeight0=control(.2), bloomWeight1=control(.7))
        data += node(7, 2, False) + node(8, 7)
        data += block(40, "MonoBehaviour", m_GameObject=ref(7), skyZenithColor=color(.1, .2, .4),
                      skyHorizonColor=color(.23, .45, .7), ambientLightZenithColor=color(.51, .61, .75),
                      ambientLightMultiplier=2, starColor=color(20, 20, 20), galaxyIntensity=.8,
                      weatherModule=ref(41), timeModule=ref(43), sunDirection=90, sunPitch=0,
                      cloudCohesion=.71, cloudColor=color(.31, .32, .62),
                      cloudHighlightColor=color(4.9, 5.1, 2.3), highAltitudeCloudColor=color(.5, 1, 1.25),
                      ambientLightHorizonColor=color(.01, .21, .51), cloudSunHighlightFalloff=11.5)
        data += block(41, "MonoBehaviour", m_GameObject=ref(7), borderHeight=.25, borderEffect=.8,
                      borderVariation=.9, cumulus=.1)
        data += block(43, "MonoBehaviour", m_GameObject=ref(7), modifiedDayPercentage=.75)
        data += block(42, "MeshRenderer", m_GameObject=ref(8), m_CastShadows=0, m_ReceiveShadows=0)
        scene.write_text(data)
        self.project = Project(root)
        self.c = Compiler(self.project, scene, root)
        self.c.runtime_config = {"schemaVersion": 1, "sourceLighting": {"schemaVersion": 1},
                                 "lightingScenarios": {"dawn": {"characterFill": {"intensity": 1.9}}}}
        self.c.variant_sets = [{"variants": {"dawn": {"root": "102"}, "other": {"root": "103"}}}]
        self.c.bindings = [{"transform": "108", "node": "cloud", "mesh": "cloud.gltf"}]
        variants = []
        for i, name in enumerate(("dawn", "other")):
            path = root / ("Assets/Probe" + str(i) + ".asset")
            env = {"skyColor": color(.1, .45, 2), "intensityMultiplier": .6}
            path.write_text(block(9, "MonoBehaviour", sceneLightingData={"environmentSettings": env}))
            variants.append({"source": path.relative_to(root).as_posix(), "fileID": "9", "name": name})
        self.c.lightmap_scenarios = [{"variants": variants}]

    def test_package_refresh_resamples_unchanged_geometry_from_the_source_topology(self):
        import hashlib
        from unity_source import Object
        from unity_source_scenarios import compile_lighting
        root = self.project.root
        points = [dict(x=x, y=y, z=z) for x, y, z in [(0, 0, 0), (1, 0, 0), (0, 1, 0), (0, 0, 1)]]
        cell = {f"indices[{i}]": i for i in range(4)}
        path = root / "Assets/Probes.asset"
        path.write_text(block(27, "LightProbes", m_Data={"m_Positions": points,
                              "m_Tetrahedralization": {"m_Tetrahedra": [cell]}}))
        guid = "a" * 32
        path.with_suffix(".asset.meta").write_text("guid: " + guid)
        self.project.paths[guid] = path
        lighting = root / "Assets/Lighting.asset"
        lighting.write_text(block(29, "LightingDataAsset", m_LightProbes=dict(guid=guid, fileID=27)))
        lighting.with_suffix(".asset.meta").write_text("guid: " + "b" * 32)
        self.project.paths["b" * 32] = lighting
        ref = {"m_LightingDataAsset": {"guid": "b" * 32, "fileID": 29}}
        self.c.docs["88"] = Object("LightmapSettings", ref, root / "Assets/Studio.unity", "88")
        variant = self.c.lightmap_scenarios[0]["variants"][0]
        variant.update(irradianceVolume={"asset": "assets:/old.aziv"}, sampling={"spacing": 77})
        owner = self.project.objects(root / variant["source"])["9"]
        rows = [dict(position=dict(x=0, y=0, z=0), coefficients=[i] * 27) for i in range(4)]
        owner.data["sceneLightingData"]["lightProbes"] = rows
        result = compile_lighting(self.c, refresh_probes=True)
        level = {"nodes": [], "irradianceVolume": {"asset": "assets:/old.aziv"}}
        result.apply(level, "dawn")
        grid = level["irradianceVolume"]
        self.assertEqual(grid, variant["irradianceVolume"])
        blob = (root / grid["asset"].removeprefix("assets:/")).read_bytes()
        self.assertEqual(grid["asset"], "assets:/irradiance-" + hashlib.sha256(blob).hexdigest()[:20] + ".aziv")
        self.assertEqual(blob[:8], b"AZIV0002")
        self.assertEqual(variant["sampling"]["method"], "tetrahedral")
        self.assertEqual(result.audit["scenarios"]["dawn"]["bake"]["sampling"], variant["sampling"])
        self.assertNotEqual(variant["sampling"]["spacing"], 77)
        rows[1]["coefficients"][0] += 2
        compile_lighting(self.c, refresh_probes=True)
        self.assertNotEqual(grid["asset"], variant["irradianceVolume"]["asset"])
        rows.pop()
        with self.assertRaisesRegex(ValueError, "probe count"):
            compile_lighting(self.c, refresh_probes=True)

    def test_package_refresh_does_not_keep_an_orphaned_probe_grid(self):
        from unity_source_scenarios import compile_lighting
        variant = self.c.lightmap_scenarios[0]["variants"][0]
        variant.update(irradianceVolume={"asset": "assets:/stale.aziv"})
        with self.assertRaisesRegex(ValueError, "probe"):
            compile_lighting(self.c, refresh_probes=True)

    def test_volume_is_evaluated_against_each_selected_root_not_the_edit_time_view(self):
        from unity_source_scenarios import compile_lighting
        source = compile_lighting(self.c)
        first, other = (scenario_lighting(self.c, name) for name in ("dawn", "other"))
        self.assertEqual(first["mainLight"]["direction"], [0, 0, -1])
        self.assertNotIn("characterFill", first)
        self.assertEqual(first["renderSettings"]["exposure"], -1)
        self.assertEqual(first["renderSettings"]["bloomThreshold"], .92)
        self.assertEqual(first["renderSettings"]["contrast"], 1.2)
        self.assertEqual(first["interiorLights"][0]["radius"], 9)
        self.assertTrue(first["interiorLights"][0]["enabled"])
        self.assertFalse(other["interiorLights"][0]["enabled"])
        self.assertEqual(other["renderSettings"]["contrast"], 1)
        self.assertEqual(other["renderSettings"]["exposure"], 0)
        self.assertFalse(other["renderSettings"]["bloomEnabled"])
        self.assertEqual(self.c.runtime_config["projectSettings"]["render.bloomPyramidLevels"], 2)
        self.assertEqual(source.audit["scenarios"]["dawn"]["main"]["fileID"], "21")
        self.assertEqual(source.audit["scenarios"]["other"]["main"]["fileID"], "22")

    def test_active_beautify_pyramid_uses_turbo_and_the_component_resolution(self):
        from unity_source_scenarios import compile_lighting
        effect = self.c.docs["32"].data
        for index in range(6):
            effect["bloomWeight" + str(index)] = control(.5)
        effect.update(turboMode=control(1), bloomResolution={"m_Value": "8", "m_OverrideState": "0"})
        compile_lighting(self.c)
        settings = self.c.runtime_config["projectSettings"]
        self.assertEqual({k: v for k, v in settings.items() if k.startswith("render.bloom")}, {
            "render.bloomPyramidLevels": 4, "render.bloomReconstruction": 2, "render.bloomResolution": 1})
        self.assertAlmostEqual(scenario_lighting(self.c, "dawn")["renderSettings"]["bloomStrength"], .36)
        self.assertFalse(scenario_lighting(self.c, "other")["renderSettings"]["bloomEnabled"])

    def test_regular_reconstruction_uses_six_levels_and_active_resolution(self):
        from unity_source_scenarios import compile_lighting
        self.c.docs["32"].data.update(turboMode=control(0), bloomResolution=control(7))
        compile_lighting(self.c)
        settings = self.c.runtime_config["projectSettings"]
        self.assertEqual(settings["render.bloomPyramidLevels"], 6)
        self.assertEqual(settings["render.bloomReconstruction"], 1)
        self.assertEqual(settings["render.bloomResolution"], 7)
        self.assertNotIn("render.bloomWide", settings)
        self.assertAlmostEqual(scenario_lighting(self.c, "dawn")["renderSettings"]["bloomStrength"], .18)

    def test_disabled_component_does_not_activate_a_pyramid(self):
        from unity_source_scenarios import compile_lighting
        self.c.docs["32"].data.update(turboMode=control(1), bloomResolution=control(2), disabled=control(1))
        compile_lighting(self.c)
        self.assertFalse(any(key.startswith("render.bloom") for key in self.c.runtime_config["projectSettings"]))

    def test_gradients_and_ambient_energy_are_from_the_selected_serialized_instance(self):
        from unity_source_scenarios import compile_lighting
        source = compile_lighting(self.c)
        sky = scenario_lighting(self.c, "dawn")["sky"]
        self.assertEqual(sky["zenithColor"], [.1, .2, .4])
        self.assertEqual(sky["horizonColor"], [.23, .45, .7])
        self.assertEqual(sky["color"], [.51, .61, .75])
        self.assertEqual(sky["intensity"], 2)
        self.assertEqual(sky["starIntensity"], 8)
        self.assertEqual(sky["cloudCoverage"], .1)
        self.assertEqual((sky["cloudBankHeight"], sky["cloudBankOpacity"], sky["cloudBankVariation"]), (.25, .8, .9))
        for value, expected in zip(sky["cloudLightDirection"], [-1, 0, 0]):
            self.assertAlmostEqual(value, expected)
        self.assertNotIn("replaceNodes", sky)
        self.assertEqual(source.audit["scenarios"]["dawn"]["atmosphere"]["stars"], [20, 20, 20])
        sky = scenario_lighting(self.c, "other")["sky"]
        self.assertEqual(sky["color"], [.05, .225, 1])
        self.assertAlmostEqual(sky["intensity"], 1.2)
        level = {"nodes": [{"id": "cloud", "components": {"azure.renderable": {"data": {"visible": True}},
                                                             "azure.animator": {}}}],
                 "unityEquipment": {"visibility": {"cloud": True}},
                 "lights": [], "renderSettings": {"tint": [1, .7, .1], "platform": False}}
        source.apply(level, "dawn")
        self.assertFalse(level["nodes"][0]["components"]["azure.renderable"]["data"]["visible"])
        self.assertFalse(level["unityEquipment"]["visibility"]["cloud"])
        self.assertNotIn("tint", level["renderSettings"])
        self.assertFalse(level["renderSettings"]["platform"])

    def test_cloud_hdr_controls_come_from_the_timed_atmosphere(self):
        from unity_source_scenarios import compile_lighting
        self.c.docs["40"].data.pop("timeModule")
        compile_lighting(self.c)
        first = scenario_lighting(self.c, "dawn")
        sky = first["sky"]
        self.assertEqual(sky["backgroundScale"], .5)
        self.assertEqual(sky["cloudColor"], [.31, .32, .62])
        self.assertEqual(sky["cloudHighlightColor"], [4.9, 5.1, 2.3])
        self.assertEqual(sky["highAltitudeCloudColor"], [.5, 1., 1.25])
        self.assertEqual(sky["hazeColor"], [.01, .21, .51])
        self.assertEqual(sky["cloudSunHighlightFalloff"], 11.5)
        self.assertEqual(sky["cloudLightDirection"], first["mainLight"]["direction"])
        self.assertNotIn("cloudLighting", scenario_lighting(self.c, "other")["sky"])

    def test_unselected_or_duplicate_profiles_are_rejected(self):
        from unity_source_scenarios import compile_lighting
        self.c.runtime_config["sourceLighting"] = {"schemaVersion": 1, "mainLight": {"intensity": 4}}
        with self.assertRaisesRegex(ValueError, "sourceLighting"):
            compile_lighting(self.c)
        self.c.runtime_config["sourceLighting"] = {"schemaVersion": 1}
        rows = self.c.lightmap_scenarios[0]["variants"]
        rows[1]["name"] = rows[0]["name"]
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            compile_lighting(self.c)

    def test_each_scenario_owns_its_primary_filter_after_selection(self):
        from unity_source_scenarios import compile_lighting
        from unity_source import Object
        self.c.docs["22"].data["m_Shadows"]["m_Type"] = 1
        light_data = dict(m_GameObject=ref(4), m_SoftShadowQuality=1,
                          m_EditorClassIdentifier="Unity.RenderPipelines.Universal.Runtime::"
                                                  "UnityEngine.Rendering.Universal.UniversalAdditionalLightData")
        self.c.docs["55"] = Object("MonoBehaviour", light_data, self.c.docs["21"].path, "55")
        source = compile_lighting(self.c)
        self.assertEqual(source.audit["scenarios"]["dawn"]["main"]["additional"]["m_SoftShadowQuality"], 1)
        self.assertEqual(scenario_lighting(self.c, "dawn")["renderSettings"]["shadowFilter"], 3)
        self.assertEqual(scenario_lighting(self.c, "other")["renderSettings"]["shadowFilter"], 1)
        for bad in (-1, 6, 1.5, True, "4"):
            self.c.runtime_config["lightingScenarios"]["other"]["renderSettings"]["shadowFilter"] = bad
            with self.assertRaisesRegex(ValueError, "shadowFilter"):
                scenario_lighting(self.c, "other")

    def test_main_shadow_tiers_follow_per_light_then_urp_fallback(self):
        from unity_source_scenarios import shadow_settings
        pipeline = {"m_SoftShadowsSupported": 1, "m_SoftShadowQuality": 3}
        for override, expected in [(0, 5), (1, 3), (2, 4), (3, 5)]:
            sun = {"shadow": {"type": 2, "strength": 1}, "additional": {"m_SoftShadowQuality": override}}
            self.assertEqual(shadow_settings(pipeline, [sun])["render.mainLightShadowFilter"], expected)
        sun["additional"]["m_SoftShadowQuality"] = 7
        with self.assertRaisesRegex(ValueError, "m_SoftShadowQuality"):
            shadow_settings(pipeline, [sun])
        pipeline["m_SoftShadowsSupported"] = 0
        self.assertEqual(shadow_settings(pipeline, [sun])["render.mainLightShadowFilter"], 1)

    def test_main_light_quality_preserves_shadow_disable_and_pipeline_modes(self):
        from unity_source_scenarios import shadow_settings
        pipeline = {"m_MainLightShadowsSupported": 1, "m_MainLightShadowmapResolution": 4096,
                    "m_SoftShadowsSupported": 1, "m_SoftShadowQuality": 3}
        source = {"shadow": {"type": 2, "strength": 1}}
        self.assertEqual(shadow_settings(pipeline, [source]), {"render.mainLightShadowQuality": 2,
                                                               "render.mainLightShadowFilter": 5})
        source["shadow"]["type"] = 1
        self.assertEqual(shadow_settings(pipeline, [source])["render.mainLightShadowFilter"], 1)
        source["shadow"]["type"] = 0
        self.assertEqual(shadow_settings(pipeline, [source])["render.mainLightShadowQuality"], 0)
