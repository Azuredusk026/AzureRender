"""Serialized Unity lighting, independent of game-specific paths and object names."""
import math
from pathlib import Path
import sys
import tempfile
import unittest

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from compile import Compiler
from unity_source import Project
from unity_light_sources import SceneLights, pipeline_settings


def block(file_id, kind, **data):
    return f"--- !u!1 &{file_id}\n" + yaml.safe_dump({kind: data})


def ref(key):
    return {"fileID": key}


def node(key, parent=0, enabled=True, **fields):
    return block(key, "GameObject", m_Name="Object", m_IsActive=int(enabled), m_Layer=0) + block(
        key + 100, "Transform", m_GameObject=ref(key), m_Father=ref(parent + 100 if parent else 0), **fields)


def lamp(key, owner, kind=1, **values):
    return block(key, "Light", m_GameObject=ref(owner), m_Type=kind, m_Color=dict(r=1, g=.5, b=.125, a=1),
                 m_Intensity=.73, m_Shadows={"m_Type": 2, "m_Bias": .02, "m_NormalBias": .31,
                                           "m_Strength": .94, "m_NearPlane": .1}, **values)


class SceneLightTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="light-source-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.scene = self.assets / "Courtyard.unity"
        self.variants = [{"variants": {"first": {"root": "102"}, "other": {"root": "103"}}}]
        self.geometry = node(1, m_LocalScale={"x": 4, "y": 2, "z": -1},
                             m_LocalPosition={"x": 1, "y": .5, "z": -3},
                             m_LocalRotation={"x": 0, "y": 1, "z": 0, "w": 1})
        self.geometry += node(2, 1, False) + node(3, 1)
        self.geometry += node(4, 2, m_LocalRotation={"x": 1, "w": 1}) + node(5, 3)
        self.geometry += lamp(201, 4) + lamp(202, 5)
        self.geometry += node(6, 2, False) + lamp(203, 6)
        self.geometry += node(7, 2) + lamp(204, 7, m_CullingMask={"m_Bits": 0})
        self.geometry += block(11, "RenderSettings", m_Sun=ref(204))

    def compile(self, extra="", sources=()):
        self.scene.write_text(self.geometry + extra)
        self.compiler = Compiler(Project(self.root), self.scene, self.root)
        return SceneLights(self.compiler, self.variants, sources)

    def test_direction_uses_composed_world_rotation_without_scale_or_translation(self):
        lights = self.compile()
        first = lights.select("first")
        self.assertEqual(first["main"]["fileID"], "201")
        self.assertEqual(lights.select("other")["main"]["fileID"], "202")
        for a, b in zip(first["main"]["direction"], [0, -1, 0]):
            self.assertAlmostEqual(a, b)
        for a, b in zip(lights.select("other")["main"]["direction"], [1, 0, 0]):
            self.assertAlmostEqual(a, b)
        self.assertEqual(first["main"]["color"], [1, .5, .125])
        self.assertEqual(first["main"]["intensity"], .73)
        self.assertEqual(first["main"]["shadow"]["strength"], .94)
        self.assertEqual(first["main"]["shadow"]["normalBias"], .31)
        self.assertFalse(any(x["active"] for x in first["lights"] if x["fileID"] in ("203", "204")))

    def test_additional_light_component_is_resolved_by_assembly_type_and_owner(self):
        identifier = "Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal."
        data = dict(m_GameObject=ref(4), m_UsePipelineSettings=0, m_AdditionalLightsShadowResolutionTier=1)
        lights = self.compile(block(228, "MonoBehaviour", m_EditorClassIdentifier="Other::Lamp", **data) +
                              block(229, "MonoBehaviour", m_EditorClassIdentifier=identifier +
                                    "UniversalAdditionalLightData", **data))
        chosen = lights.select("first")["main"]
        self.assertEqual(chosen["additional"]["fileID"], "229")
        self.assertEqual(chosen["additional"]["m_UsePipelineSettings"], 0)
        self.assertEqual(chosen["additional"]["m_AdditionalLightsShadowResolutionTier"], 1)
        self.assertNotIn("additional", lights.select("other")["main"])

    def test_light_type_spot_cones_and_baking_flags_come_from_components(self):
        lights = self.compile(node(8, 2, m_LocalPosition={"x": 2, "y": 1, "z": 3}) +
                              lamp(205, 8, 2, m_Range=7, m_Lightmapping=4) +
                              node(9, 3) + lamp(206, 9, 0, m_SpotAngle=60, m_InnerSpotAngle=25) +
                              node(10, 2) + lamp(207, 10, 2, m_Lightmapping=2))
        first = lights.select("first")
        by_id = {q["fileID"]: q for q in first["lights"]}
        self.assertEqual(by_id["205"]["type"], "point")
        for a, b in zip(by_id["205"]["position"], [-2, 2.5, 11]):
            self.assertAlmostEqual(a, b)
        self.assertEqual(by_id["205"]["radius"], 7)
        self.assertTrue(by_id["207"]["bakedOnly"])
        self.assertFalse(by_id["206"]["active"])
        self.assertEqual(by_id["206"]["type"], "spot")
        self.assertAlmostEqual(by_id["206"]["outerCone"], math.pi / 6)
        self.assertAlmostEqual(by_id["206"]["innerCone"], math.radians(12.5))
        controls = {q["id"]: q for q in first["interiorLights"]}
        self.assertTrue(controls["node-108-light-205"]["enabled"])
        self.assertFalse(controls["node-110-light-207"]["enabled"])
        self.assertFalse(controls["node-109-light-206"]["enabled"])
        self.assertTrue(lights.select("other")["interiorLights"][1]["enabled"])

    def test_urp_additional_lights_keep_inverse_square_near_field_and_disable_mode(self):
        lights = self.compile(node(8, 2) + lamp(208, 8, 2, m_Range=1) +
                              node(9, 2) + lamp(209, 9, 0, m_Range=1))
        def controls():
            return lights.select("first")["interiorLights"]

        self.assertEqual([v["falloff"] for v in controls()], ["smooth-inverse-square"] * 2)
        for mode in (1, 2):
            lights.pipeline["pipeline"]["m_AdditionalLightsRenderingMode"] = mode
            self.assertEqual([v["falloff"] for v in controls()], ["inverse-square"] * 2)
        lights.pipeline["pipeline"]["m_AdditionalLightsRenderingMode"] = 0
        self.assertEqual([v["enabled"] for v in controls()], [False, False])
        self.assertTrue(all("falloff" not in v for v in controls()))

    def test_compiles_literal_startup_activations_on_the_serialized_receiver_only(self):
        script = self.assets / "Toggle.cs"
        script.write_text("class Toggle { void Awake() { front.SetActive(value: true); back.SetActive(false); }}")
        script.with_suffix(".cs.meta").write_text("guid: " + "a" * 32)
        component = block(300, "MonoBehaviour", m_Script={"guid": "a" * 32, "fileID": 11500000},
                          m_GameObject=ref(1), front=ref(8), back=ref(9))
        extra = node(8, 1, False) + node(9, 1) + lamp(205, 8, 2) + lamp(206, 9, 2) + component
        extra += block(301, "MeshRenderer", m_GameObject=ref(8), m_CastShadows=2, m_ReceiveShadows=0)
        light = self.compile(extra, ["Assets/Toggle.cs"])
        self.assertEqual(light.activations, {"108": True, "109": False})
        selected = light.select("first")
        self.assertEqual([x["enabled"] for x in selected["interiorLights"]], [True, False])
        cast, = light.renderers
        self.assertEqual((cast["transform"], cast["casting"], cast["receive"]), ("108", 2, False))
        self.assertIn("Assets/Toggle.cs", self.compiler.project.dependencies)
        script.write_text("class Toggle { void Awake() { if (flag) front.SetActive(true); }}")
        with self.assertRaisesRegex(ValueError, "Awake"):
            self.compile(extra, ["Assets/Toggle.cs"])

    def test_invalid_or_ambiguous_sources_fail_before_scenario_publication(self):
        with self.assertRaisesRegex(ValueError, "directional"):
            self.compile(node(8, 2) + lamp(205, 8)).select("first")
        with self.assertRaisesRegex(ValueError, "shadow"):
            self.compile(block(303, "MeshRenderer", m_GameObject=ref(4), m_CastShadows=9))
        with self.assertRaisesRegex(ValueError, "cycle"):
            self.compile(node(9, 9) + lamp(206, 9, 0))
        with self.assertRaisesRegex(ValueError, "nonfinite|finite"):
            self.compile(node(8, 1) + lamp(208, 8, 2, m_Range="NaN"))

    def test_current_quality_selects_urp_shadow_settings_and_keeps_the_source_digest(self):
        settings = self.root / "ProjectSettings"
        settings.mkdir()
        f = settings / "QualitySettings.asset"
        f.write_text(block(1, "QualitySettings", m_CurrentQuality=1, m_QualitySettings=[
            {}, {"customRenderPipeline": {"guid": "c" * 32, "fileID": 10}}]))
        (settings / "GraphicsSettings.asset").write_text(block(1, "GraphicsSettings", m_LightsUseLinearIntensity=1))
        asset = self.assets / "Pipeline.asset"
        asset.write_text(block(10, "MonoBehaviour", m_ShadowDistance=37, m_ShadowCascadeCount=2,
                               m_MainLightShadowmapResolution=2048, m_SoftShadowsSupported=1,
                               m_AdditionalLightShadowsSupported=1))
        asset.with_suffix(".asset.meta").write_text("guid: " + "c" * 32)
        project = Project(self.root)
        data = pipeline_settings(project)
        self.assertTrue(data["linearIntensity"])
        self.assertEqual(data["pipeline"]["m_ShadowDistance"], 37)
        self.assertEqual(data["pipeline"]["m_ShadowCascadeCount"], 2)
        self.assertEqual(data["pipeline"]["m_AdditionalLightShadowsSupported"], 1)
        self.assertIn("Assets/Pipeline.asset", project.dependencies)
        self.assertEqual(len(data["settings"]["ProjectSettings/QualitySettings.asset"]), 64)
        f.write_text(block(1, "QualitySettings", m_CurrentQuality=3, m_QualitySettings=[{}]))
        with self.assertRaisesRegex(ValueError, "quality"):
            pipeline_settings(Project(self.root))
