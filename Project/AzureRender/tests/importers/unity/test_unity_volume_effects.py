"""Synthetic global post-processing profiles with local and external components."""
from pathlib import Path
from types import SimpleNamespace
import math
import sys
import tempfile
import unittest

import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_environment import compile_volumes
from unity_source import Object, Project
from unity_volume_types import volume_type


def prop(value, on=True):
    return {"m_Value": value, "m_OverrideState": int(on)}


class VolumeEffects(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="unity-volume-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.file = self.assets / "Global.asset"
        self.file.with_suffix(".asset.meta").write_text("guid: " + "b" * 32)
        self.ref = {"fileID": 1, "guid": "b" * 32}

    def volume(self, *effects, weight=1, priority=0, path=None, ref=None):
        filename = path or self.file
        profile = {"m_EditorClassIdentifier": "Unity.RenderPipelines.Core.Runtime::UnityEngine.Rendering.VolumeProfile",
                   "components": [{"fileID": n} for n in range(2, len(effects) + 2)]}
        filename.write_text("".join("--- !u!114 &" + str(n) + "\n" + yaml.safe_dump({"MonoBehaviour": fields})
                                    for n, fields in enumerate([profile, *effects], 1)))
        return Object("MonoBehaviour", {"m_IsGlobal": "1", "sharedProfile": ref or self.ref,
                                        "weight": weight, "priority": priority}, filename, "40")

    def compile(self, *volumes):
        context = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
        compile_volumes(context, volumes)
        self.records = context.environment
        self.warnings = context.project.warnings
        return context.settings

    @staticmethod
    def beautify(**fields):
        return {"m_EditorClassIdentifier": "Unity.RenderPipelines.Universal.Runtime::Beautify.Universal.Beautify",
                "m_Name": "Renamed", "active": 1, **fields}

    def test_bloom_resolution_uses_integer_interpolation_and_effective_priority(self):
        from unity_beautify import bloom_settings
        base = self.beautify(turboMode=prop(1), bloomIntensity=prop(.25), bloomResolution=prop(10))
        changed = self.beautify(turboMode=prop(0), bloomResolution=prop(1))
        top = self.assets / "Top.asset"
        top.with_suffix(".asset.meta").write_text("guid: " + "c" * 32)
        high = self.volume(changed, priority=5, weight=.5, path=top, ref={"fileID": 1, "guid": "c" * 32})
        low = self.volume(base)
        ctx = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
        stack = compile_volumes(ctx, [high, low])
        self.assertEqual(bloom_settings(ctx.project, [stack]), {
            "render.bloomPyramidLevels": 6, "render.bloomReconstruction": 1, "render.bloomResolution": 5})
        self.assertEqual(ctx.settings["bloomStrength"], .25)
        self.assertEqual(ctx.environment[1]["effects"][0]["overrides"]["bloomResolution"], "1")

    def test_weight_zero_and_inactive_modes_never_select_the_fast_pyramid(self):
        from unity_beautify import bloom_settings
        effect = self.beautify(turboMode=prop(1, False), bloomIntensity=prop(.3), bloomResolution=prop(9, False))
        disabled = self.beautify(turboMode=prop(1), bloomResolution=prop(7))
        disabled["active"] = 0
        volume = self.volume(effect, disabled)
        ctx = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
        stack = compile_volumes(ctx, [volume])
        self.assertEqual(bloom_settings(ctx.project, [stack]), {
            "render.bloomPyramidLevels": 6, "render.bloomReconstruction": 1, "render.bloomResolution": 1})
        volume.data["weight"] = 0
        self.assertEqual(bloom_settings(ctx.project, [compile_volumes(ctx, [volume])]), {})

    def test_incompatible_scenarios_keep_individual_strengths_but_share_a_normalized_filter(self):
        from unity_beautify import bloom_settings
        one = self.beautify(turboMode=prop(1), bloomIntensity=prop(.25), bloomResolution=prop(3))
        two = self.beautify(turboMode=prop(0), bloomIntensity=prop(.1), bloomResolution=prop(10))
        volumes = [self.volume(one), self.volume(two, path=self.assets / "Alt.asset", ref={"fileID": 1})]
        project = Project(self.root)
        contexts = [SimpleNamespace(project=project, settings={}, environment=[], output=self.root) for _ in volumes]
        stacks = [compile_volumes(c, [v]) for c, v in zip(contexts, volumes)]
        self.assertEqual(bloom_settings(project, stacks), {"render.bloomPyramidLevels": 6, "render.bloomWide": True})
        self.assertEqual([c.settings["bloomStrength"] for c in contexts], [.5, .1])
        self.assertIn("incompatible", project.warnings[-1]["reason"])

    def test_unsupported_bloom_modes_keep_the_source_and_report_the_fallback(self):
        from unity_beautify import bloom_settings
        for option in ("bloomCustomize", "bloomQuickerBlur", "bloomAntiflicker"):
            with self.subTest(option=option):
                effect = self.beautify(bloomIntensity=prop(.2), turboMode=prop(1), **{option: prop(1)})
                volume = self.volume(effect)
                ctx = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
                stack = compile_volumes(ctx, [volume])
                settings = bloom_settings(ctx.project, [stack])
                self.assertTrue(settings["render.bloomWide"])
                self.assertNotIn("render.bloomReconstruction", settings)
                self.assertEqual(ctx.project.warnings[-1]["field"], option)
                self.assertEqual(ctx.environment[0]["effects"][0]["overrides"][option], "1")

    def test_bloom_resolution_rejects_invalid_active_values(self):
        for value in (0, 11, 2.5, "NaN"):
            with self.subTest(value=value), self.assertRaisesRegex(ValueError, "bloomResolution"):
                self.compile(self.volume(self.beautify(bloomResolution=prop(value), bloomIntensity=prop(.2))))

    def test_vignette_uses_squared_source_distances_and_honours_weight(self):
        rings = self.beautify(vignettingOuterRing=prop(.64), vignettingInnerRing=prop(.91),
                              vignettingAspectRatio=prop(1), vignettingColor=prop(dict(r=1, g=1, b=1, a=1), False))
        settings = self.compile(self.volume(rings))
        self.assertAlmostEqual(settings["vignetteOuter"], 1.2)
        self.assertAlmostEqual(settings["vignetteInner"], .6)
        self.assertEqual(settings["vignetteStrength"], 1)
        weighted = self.compile(self.volume(rings, weight=.5))
        self.assertAlmostEqual((weighted["vignetteInner"] / 2) ** 2, 1 - .91 * .5)
        self.assertAlmostEqual((weighted["vignetteOuter"] / 2) ** 2, 1 - .64 * .5)
        self.assertFalse(self.warnings)

    def test_vignette_preserves_masked_or_coloured_source_without_enabling_a_black_mask(self):
        for key, value in (("vignettingMask", {"fileID": 112}), ("vignettingAspectRatio", .6),
                           ("vignettingBlink", .2), ("vignettingFade", .4), ("vignettingCircularShape", 1),
                           ("vignettingCenter", {"x": .2, "y": .5}),
                           ("vignettingColor", {"r": .2, "g": .3, "b": .4, "a": 1})):
            with self.subTest(key=key):
                effect = self.beautify(vignettingOuterRing=prop(.3), vignettingInnerRing=prop(.8),
                                       **{key: prop(value)})
                settings = self.compile(self.volume(effect))
                self.assertNotIn("vignetteStrength", settings)
                self.assertIn(key, self.records[0]["effects"][0]["overrides"])
                self.assertTrue(self.warnings)
        disabled = self.beautify(disabled=prop(1), vignettingOuterRing=prop(.3), vignettingInnerRing=prop(.8))
        self.assertNotIn("vignetteStrength", self.compile(self.volume(disabled)))

    def test_vignette_preserves_black_opacity_and_validates_limits(self):
        black = self.beautify(vignettingOuterRing=prop(.6), vignettingInnerRing=prop(.8),
                              vignettingColor=prop(dict(r=0, g=0, b=0, a=.3)))
        self.assertAlmostEqual(self.compile(self.volume(black))["vignetteStrength"], .3)
        for key, value in (("vignettingInnerRing", -.2), ("vignettingOuterRing", 1.3)):
            with self.assertRaisesRegex(ValueError, key):
                self.compile(self.volume(self.beautify(**{key: prop(value)})))

    def test_vignette_respects_stack_priority_and_preserves_active_urp_effect(self):
        source = self.beautify(vignettingOuterRing=prop(.5), vignettingInnerRing=prop(.82),
                               vignettingMask=prop({"fileID": 0}))
        override = self.beautify(vignettingOuterRing=prop(.3))
        fields = self.compile(self.volume(source, override))
        self.assertAlmostEqual(fields["vignetteOuter"], 2 * math.sqrt(.7))
        self.assertAlmostEqual(fields["vignetteInner"], 2 * math.sqrt(.18))
        urp = {"m_EditorClassIdentifier":
               "Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal.Vignette",
               "active": 1, "intensity": prop(.4)}
        fields = self.compile(self.volume(urp, source))
        self.assertEqual(fields["vignetteStrength"], .4)
        self.assertNotIn("vignetteOuter", fields)
        self.assertTrue(self.warnings)

    def test_early_contrast_precedes_brightness_and_urp_trackballs(self):
        track = {"m_EditorClassIdentifier":
                 "Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal.LiftGammaGain",
                 "active": 1, "gamma": prop(dict(x=1, y=1, z=1, w=0))}
        for scale in (.61, 1.19):
            volume = self.volume(self.beautify(contrast=prop(1.14), brightness=prop(scale)), track)
            context = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
            camera = {"beautifyEvent": 500}
            compile_volumes(context, [volume], camera=camera)
            self.assertTrue(camera["contrastBeforeGrade"])
            grade = context.settings
            self.assertIs(grade["sceneLinearGrade"], True)
            self.assertEqual(grade["sceneTint"], [1.] * 3)
            self.assertEqual(grade["contrast"], 1.14)
            for value in (.14, .25, .65):
                expected = ((value - .5) * 1.14 + .5) * scale
                for lift, tint in zip(grade["gradeLift"], grade["tint"]):
                    contrasted = (value - .5) * grade["contrast"] + .5
                    actual = contrasted * (2 ** grade["exposure"]) * tint * (1 - lift) + lift
                    self.assertAlmostEqual(actual, expected)

    def test_early_linear_grade_without_contrast_and_unrelated_tint_do_not_leak(self):
        for early, active, override in ((True, True, True), (True, True, False),
                                        (False, True, True), (True, False, True)):
            tint = prop(dict(r=1, g=.2, b=0, a=.8), override)
            effect = self.beautify(brightness=prop(.5), tintColor=tint, disabled=prop(int(not active)))
            vol = self.volume(effect, weight=.5)
            ctx = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
            compile_volumes(ctx, [vol], camera={"beautifyEvent": 500 if early else 550})
            if not early or not active:
                self.assertNotIn("sceneLinearGrade", ctx.settings)
                self.assertNotIn("sceneTint", ctx.settings)
                continue
            self.assertIs(ctx.settings["sceneLinearGrade"], True)
            self.assertNotIn("tint", ctx.settings)
            # ColorParameter starts white with zero alpha. Blend channels and alpha independently.
            for actual, expected in zip(ctx.settings["sceneTint"], [1., .84, .8] if override else [1.] * 3):
                self.assertAlmostEqual(actual, expected)

    def test_scene_tint_in_a_linear_project_uses_material_color_and_unmodified_alpha(self):
        project = self.root / "ProjectSettings"
        project.mkdir()
        (project / "ProjectSettings.asset").write_text("--- !u!129 &1\nPlayerSettings:\n  m_ActiveColorSpace: 1\n")
        vol = self.volume(self.beautify(tintColor=prop(dict(r=1, g=.5, b=0, a=.5))))
        ctx = SimpleNamespace(project=Project(self.root), settings={}, environment=[], output=self.root)
        compile_volumes(ctx, [vol], camera={"beautifyEvent": 500})
        self.assertAlmostEqual(ctx.settings["sceneTint"][1], .5 + .5 * ((.5 + .055) / 1.055) ** 2.4)

    def test_active_linear_effect_preserves_disabled_options_but_ignores_inactive_warm_tint(self):
        values = self.beautify(tonemap=prop(0), tonemapExposurePre=prop(5), brightness=prop(1.25),
                               contrast=prop(.85), saturate=prop(0), bloomIntensity=prop(.4),
                               bloomSpread=prop(.26), bloomThreshold=prop(1.33),
                               tintColor=prop(dict(r=1, g=.1, b=.1, a=1), False))
        settings = self.compile(self.volume(values))
        self.assertEqual(settings["contrast"], .85)
        self.assertEqual(settings["vibrance"], 0)
        self.assertNotIn("saturation", settings)
        self.assertFalse(settings["toneMapping"])
        self.assertAlmostEqual(settings["exposure"], math.log2(1.25))
        self.assertNotIn("tint", settings)
        self.assertTrue(settings["bloomEnabled"])
        self.assertEqual((settings["bloomStrength"], settings["bloomThreshold"]), (.4, 1.33))
        self.assertAlmostEqual(settings["bloomScatter"], .05 + .26 * .9)
        effect, = self.records[0]["effects"]
        self.assertEqual(effect["type"], "Beautify")
        self.assertEqual(effect["source"], "Assets/Global.asset")
        self.assertNotIn("tintColor", effect["overrides"])
        self.assertIn("tintColor", effect["parameters"])

    def test_linear_transfer_and_adaptive_chroma_are_distinct_from_urp_saturation(self):
        project = self.root / "ProjectSettings"
        project.mkdir()
        (project / "ProjectSettings.asset").write_text("--- !u!129 &1\nPlayerSettings:\n  m_ActiveColorSpace: 1\n")
        urp = {"m_EditorClassIdentifier": "Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal.ColorAdjustments",
               "active": 1, "saturation": prop(-20)}
        effect = self.beautify(contrast=prop(1.22), saturate=prop(1.42), bloomIntensity=prop(.3),
                               bloomSpread=prop(1), bloomThreshold=prop(1.1), turboMode=prop(1))
        settings = self.compile(self.volume(urp, effect))
        self.assertAlmostEqual(settings["contrast"], 1.1)
        self.assertAlmostEqual(settings["bloomThreshold"], 1.21)
        self.assertAlmostEqual(settings["bloomScatter"], .95)
        self.assertAlmostEqual(settings["bloomStrength"], .6)
        self.assertAlmostEqual(settings["saturation"], .8)
        self.assertAlmostEqual(settings["vibrance"], 1.42)
        self.assertAlmostEqual(self.compile(self.volume(self.beautify(saturate=prop(-2)), weight=.5))["vibrance"], -1)
        self.assertFalse(self.warnings)

    def test_active_bloom_uses_component_defaults_before_blending_overrides(self):
        base = self.beautify(bloomIntensity=prop(.8), bloomSpread=prop(.91, False),
                             bloomThreshold=prop(2, False))
        settings = self.compile(self.volume(base))
        self.assertAlmostEqual(settings["bloomScatter"], .5)
        self.assertAlmostEqual(settings["bloomThreshold"], .75)
        folder = self.root / "ProjectSettings"
        folder.mkdir()
        (folder / "ProjectSettings.asset").write_text("--- !u!129 &1\nPlayerSettings:\n  m_ActiveColorSpace: 1\n")
        settings = self.compile(self.volume(base))
        self.assertAlmostEqual(settings["bloomThreshold"], .75 ** 2)
        weighted = self.compile(self.volume(self.beautify(bloomIntensity=prop(.8), bloomThreshold=prop(1.25)),
                                            weight=.5))
        self.assertAlmostEqual(weighted["bloomThreshold"], 1)
        inactive = self.compile(self.volume(self.beautify(bloomIntensity=prop(0))))
        self.assertNotIn("bloomScatter", inactive)
        self.assertNotIn("bloomThreshold", inactive)

    def test_urp_trackball_and_beautify_use_the_same_volume_priority_stack(self):
        base = self.volume(self.beautify(brightness=prop(.5), contrast=prop(.5), bloomIntensity=prop(.8)),
                           {"m_EditorClassIdentifier":
                            "Unity.RenderPipelines.Universal.Runtime::UnityEngine.Rendering.Universal.LiftGammaGain",
                            "lift": prop(dict(x=.4, y=.7, z=1, w=0))}, priority=2)
        override = self.assets / "Stack.asset"
        override.with_suffix(".asset.meta").write_text("guid: " + "d" * 32)
        top = self.volume(self.beautify(contrast=prop(1.5), brightness=prop(1.5), bloomIntensity=prop(.4),
                                       tonemap=prop(2), tonemapExposurePre=prop(1.5)),
                          weight=.5, priority=3, path=override, ref={"fileID": 1, "guid": "d" * 32})
        settings = self.compile(top, base)
        self.assertAlmostEqual(settings["contrast"], 1)
        self.assertAlmostEqual(settings["bloomStrength"], .6)
        self.assertAlmostEqual(settings["exposure"], math.log2(1.25))
        self.assertLess(settings["gradeLift"][0], settings["gradeLift"][2])
        self.assertEqual((settings["toneMapping"], settings["toneCurve"]), (True, "aces"))

    def test_weight_zero_disabled_effect_and_unrelated_script_are_inert(self):
        for fields, weight in (({}, 0), ({"active": 0}, 1), ({"disabled": prop(1)}, 1),
                               ({"m_EditorClassIdentifier": "Unrelated::Beautify"}, 1)):
            settings = self.compile(self.volume(self.beautify(**fields, brightness=prop(2)), weight=weight))
            self.assertFalse(settings)

    def test_assembly_and_script_source_discovery_require_the_actual_type(self):
        extension = self.assets / "Unity.RenderPipelines.Universal.Runtime.dll"
        extension.write_bytes(b"synthetic")
        extension.with_suffix(".dll.meta").write_text("guid: " + "e" * 32)
        script = self.assets / "Beautify.cs"
        script.write_text("namespace Beautify.Universal { public class Beautify : VolumeComponent {} }")
        script.with_suffix(".cs.meta").write_text("guid: " + "c" * 32)
        self.file.touch()
        project = Project(self.root)
        for letter, number, expected in (("e", -1065164590, "Beautify"), ("e", 1, None), ("c", 11500000, "Beautify")):
            source = {"m_Script": {"guid": letter * 32, "fileID": str(number)}}
            effect = Object("MonoBehaviour", source, self.file, "1")
            self.assertEqual(volume_type(project, effect), expected)

    def test_bad_parameters_fail_at_the_owner_and_unsupported_curves_are_reported(self):
        for key, val in (("brightness", "inf"), ("bloomThreshold", -1), ("tonemap", 7),
                         ("saturate", "NaN"), ("bloomSpread", 20)):
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, key):
                self.compile(self.volume(self.beautify(**{key: prop(val)})))
        settings = self.compile(self.volume(self.beautify(tonemap=prop(3))))
        self.assertNotIn("toneCurve", settings)
        self.assertTrue(any(w["field"] == "tonemap" for w in self.warnings))
