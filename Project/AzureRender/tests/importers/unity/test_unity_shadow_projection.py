"""Synthetic URP shadow projections with resident lighting selections."""
from copy import deepcopy
from pathlib import Path
import math
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class ShadowProjection(unittest.TestCase):
    def setUp(self):
        self.pipeline = {"m_MainLightShadowsSupported": 1, "m_ShadowCascadeCount": 4,
                         "m_Cascade2Split": .42, "m_Cascade4Split": dict(x=".09", y=".3", z=".72"),
                         "m_AdditionalLightsRenderingMode": 1, "m_AdditionalLightShadowsSupported": 1,
                         "m_ShadowDepthBias": .7, "m_ShadowNormalBias": .2, "m_SoftShadowsSupported": 1,
                         "m_SoftShadowQuality": 3, "m_AdditionalLightsShadowResolutionTierHigh": 1024}
        self.light = dict(id="cone", type="spot", active=True, bakedOnly=False, intensity=.2,
                          shadow={"type": 2, "strength": 1, "bias": .09, "normalBias": .06, "nearPlane": .3},
                          additional={"m_UsePipelineSettings": 1, "m_AdditionalLightsShadowResolutionTier": 2,
                                      "m_SoftShadowQuality": 0}, outerCone=math.pi / 4, radius=8)
        self.level = {"lights": [{"id": "cone", "nodeId": "lamp", "enabled": False}],
                      "renderSettings": {"exposure": 3}, "nodes": [{"id": "lamp", "components": {}}]}

    def plan(self, *others):
        from unity_shadow_projection import plan_shadows
        return plan_shadows(self.pipeline, [{"lights": [x]} for x in (self.light, *others)])

    def test_urp_splits_are_level_controls_shared_by_all_times(self):
        from unity_shadow_projection import apply_shadows
        plan = self.plan()
        apply_shadows(self.level, plan)
        self.assertEqual(self.level["renderSettings"], {"exposure": 3,
                         "shadowCascadeFractions": {"2": [.42], "4": [.09, .3, .72]}})
        self.pipeline["m_MainLightShadowsSupported"] = 0
        apply_shadows(self.level, self.plan(), plan)
        self.assertEqual(self.level["renderSettings"], {"exposure": 3})

    def test_active_split_requires_increasing_finite_interior_fractions(self):
        for invalid in (["NaN", .2, .6], [0, .2, .6], [.1, .4, .2], [.1, .1, .8], [.1, .2, 1]):
            self.pipeline["m_Cascade4Split"] = dict(zip("xyz", invalid))
            with self.assertRaisesRegex(ValueError, "m_Cascade4Split"):
                self.plan()
        self.pipeline["m_ShadowCascadeCount"] = 2
        self.assertEqual(self.plan()["cascadeFractions"], {"2": [.42]})

    def test_soft_spot_uses_source_bias_footprint_and_source_softness(self):
        from unity_shadow_projection import apply_shadows
        plan = self.plan(dict(self.light, active=False))
        apply_shadows(self.level, plan)
        row = self.level["nodes"][0]["components"]["azure.object-shadow"]
        self.assertEqual(row["version"], 1)
        self.assertTrue(row["data"]["enabled"])
        self.assertEqual(row["data"]["localNear"], .3)
        self.assertAlmostEqual(row["data"]["normalBias"], .2 * 8 / 1024 * 2.5)
        self.assertAlmostEqual(row["data"]["lightBias"], .7 * 8 / 1024 * 2.5)
        self.assertEqual((row["data"]["filterRadiusX"], row["data"]["filterRadiusY"]), (3.5, 3.5))
        self.assertEqual(plan["spots"]["cone"]["resolution"], 1024)
        self.assertFalse(self.level["lights"][0]["enabled"])

    def test_point_uses_cubemap_frustum_without_normal_offset_and_refreshes_the_owner(self):
        from unity_shadow_projection import apply_shadows
        self.light["type"] = "point"
        self.light.pop("outerCone")
        plan = self.plan()
        item = plan["points"]["cone"]
        self.assertFalse(plan["spots"])
        self.assertFalse(plan["recordOnly"])
        self.assertEqual(item["resolution"], 1024)
        self.assertEqual(item["settings"]["localNear"], .3)
        self.assertEqual(item["settings"]["normalBias"], 0)
        self.assertAlmostEqual(item["settings"]["lightBias"], .7 * 8 / 1024 * math.tan(math.radians(45.335)) * 2.5)
        self.assertAlmostEqual(item["settings"]["filterRadiusX"], 3.5 * 341 / 1024)
        apply_shadows(self.level, plan)
        self.assertEqual(self.level["nodes"][0]["components"]["azure.object-shadow"]["data"], item["settings"])
        self.light["shadow"].update(type=1, nearPlane=.08)
        hard = self.plan()
        apply_shadows(self.level, hard, plan)
        data = self.level["nodes"][0]["components"]["azure.object-shadow"]["data"]
        self.assertEqual((data["localNear"], data["filterRadiusY"], data["normalBias"]), (.08, 0, 0))
        self.assertAlmostEqual(data["lightBias"], .7 * 8 / 1024 * math.tan(math.radians(45.25)))
        self.light["active"] = False
        apply_shadows(self.level, self.plan(), hard)
        self.assertEqual(self.level["nodes"][0]["components"], {})

    def test_local_near_must_fit_the_authored_radius_and_varying_projection_is_retained(self):
        for kind in ("point", "spot"):
            self.light["type"] = kind
            for near in (-.01, 8, 90, math.nan):
                self.light["shadow"]["nearPlane"] = near
                self.assertEqual(self.plan()["recordOnly"]["cone"], "invalid-shadow-near")
            self.light["shadow"].pop("nearPlane")
            item = self.plan()[kind + "s"]["cone"]
            self.assertNotIn("localNear", item["settings"])
            other = deepcopy(self.light)
            other["shadow"]["nearPlane"] = .05
            self.assertEqual(self.plan(other)["recordOnly"]["cone"], "varying-shadow-projection")

    def test_point_and_spot_share_eight_logical_pages_only_when_simultaneous(self):
        from unity_shadow_projection import plan_shadows
        points = [dict(self.light, type="point", id=str(i)) for i in range(8)]
        separate = plan_shadows(self.pipeline, [{"lights": points}, {"lights": [self.light]}])
        self.assertEqual(len(separate["points"]), 8)
        self.assertEqual(len(separate["spots"]), 1)
        packed = plan_shadows(self.pipeline, [{"lights": [self.light, *points]}])
        self.assertFalse(packed["points"] or packed["spots"])
        self.assertEqual(set(packed["recordOnly"].values()), {"local-shadow-atlas-capacity"})

    def test_per_light_bias_and_hard_filter_do_not_inherit_global_soft_shadow(self):
        self.light["additional"]["m_UsePipelineSettings"] = 0
        self.light["shadow"]["type"] = 1
        settings = self.plan()["spots"]["cone"]["settings"]
        self.assertAlmostEqual(settings["normalBias"], .06 * 8 / 1024)
        self.assertAlmostEqual(settings["lightBias"], .09 * 8 / 1024)
        self.assertEqual(settings["filterRadiusX"], 0)
        self.assertEqual(settings["filterRadiusY"], 0)

    def test_distinct_soft_tier_and_resolution_scale_the_projection(self):
        self.light["additional"].update(m_AdditionalLightsShadowResolutionTier=0, m_SoftShadowQuality=1)
        self.pipeline["m_AdditionalLightsShadowResolutionTierLow"] = 512
        settings = self.plan()["spots"]["cone"]["settings"]
        self.assertAlmostEqual(settings["lightBias"], .7 * 8 / 512 * 1.5)
        self.assertEqual(settings["filterRadiusX"], 3)

    def test_switches_and_incompatible_sources_cannot_enable_spurious_shadows(self):
        for patch in ({"active": False}, {"bakedOnly": True}, {"type": "point"},
                      {"outerCone": math.pi / 2}, {"intensity": 0}, {"shadow": {"type": 0}},
                      {"shadow": {"type": 2, "strength": .3}}):
            with self.subTest(patch=patch):
                override = dict(self.light, **patch)
                from unity_shadow_projection import plan_shadows
                self.assertFalse(plan_shadows(self.pipeline, [{"lights": [override]}])["spots"])
        self.assertFalse(self.plan(dict(self.light, shadow={"type": 0}))["spots"])
        self.pipeline["m_AdditionalLightShadowsSupported"] = 0
        self.assertFalse(self.plan()["spots"])

    def test_shadow_atlas_capacity_is_checked_per_selection_and_keeps_disjoint_lamps(self):
        from unity_shadow_projection import plan_shadows
        lamps = [dict(self.light, id=f"cone{i}") for i in range(9)]
        plan = plan_shadows(self.pipeline, [{"lights": lamps[:7]}, {"lights": lamps[7:]}])
        self.assertEqual(len(plan["spots"]), 9)
        packed = plan_shadows(self.pipeline, [{"lights": lamps}])
        self.assertFalse(packed["spots"])
        self.assertEqual(set(packed["recordOnly"].values()), {"spot-atlas-capacity"})

    def test_spot_shadow_is_not_bound_for_custom_layers_or_non_unit_strength(self):
        self.light["additional"]["m_CustomShadowLayers"] = 1
        self.assertEqual(self.plan()["recordOnly"], {"cone": "custom-shadow-layers"})
        self.light["additional"]["m_CustomShadowLayers"] = 0
        self.light["shadow"]["strength"] = .5
        self.assertEqual(self.plan()["recordOnly"], {"cone": "partial-shadow-strength"})

    def test_refresh_removes_only_generated_components(self):
        from unity_shadow_projection import apply_shadows
        plan = self.plan()
        other = {"id": "user", "components": {"azure.object-shadow": {"data": {"enabled": True}}}}
        self.level["nodes"].append(deepcopy(other))
        apply_shadows(self.level, plan)
        apply_shadows(self.level, plan, plan)
        self.light["shadow"]["type"] = 0
        apply_shadows(self.level, self.plan(), plan)
        self.assertEqual(self.level["nodes"][0]["components"], {})
        self.assertEqual(self.level["nodes"][1], other)

    def test_authored_component_and_invalid_occupancy_are_protected(self):
        from unity_shadow_projection import apply_shadows
        for kind in ("azure.object-shadow", "azure.renderable"):
            node = self.level["nodes"][0]
            node["components"] = {kind: {"data": {"enabled": True}}}
            before = deepcopy(node)
            with self.assertRaisesRegex(ValueError, "lamp"):
                apply_shadows(self.level, self.plan())
            self.assertEqual(node, before)
