"""Desktop atmosphere layers, texture origins, shared image sets and live weather overrides."""
from copy import deepcopy
from pathlib import Path
from types import SimpleNamespace
import struct
import sys
import tempfile
import unittest

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from test_unity_light_sources import block, ref
from unity_scenarios import scenario_lighting
from unity_source import Object, Project
from unity_source_atmosphere import Atmospheres


def rgb(r, g, b):
    return dict(r=r, g=g, b=b)


class SkyMaterialTests(unittest.TestCase):
    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="sky-layers-")
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.output = self.root / "build"
        self.output.mkdir()
        self.docs = {}
        self.sky = dict(m_GameObject=ref(1), weatherModule=ref(3), timeModule=ref(4),
                        skyHorizonColor=rgb(.6, .5, .4), skyZenithColor=rgb(.2, .3, .1),
                        ambientLightHorizonColor=rgb(.2, .1, .4), cloudColor=rgb(.6, .4, .1),
                        highAltitudeCloudColor=rgb(1, .9, .5), cloudHighlightColor=rgb(2, 3, 4),
                        cloudMainScale=37, cloudDetailAmount=25, starColor=rgb(31, 8, 12),
                        fogDensityMultiplier=1.5, fogStart1=5, fogStart2=8, fogStart3=12, fogStart4=35,
                        fogColor1=dict(r=.2, g=.2, b=.5, a=.03), fogColor5=dict(r=.7, g=.1, b=.9, a=.64))
        self.scene = self.assets / "Any.unity"
        self.docs["2"] = Object("MonoBehaviour", self.sky, self.scene, "2")
        self.docs["3"] = Object("MonoBehaviour", {"cumulus": .1, "cirrus": .4, "fogDensity": 1}, self.scene, "3")
        self.docs["4"] = Object("MonoBehaviour", {"modifiedDayPercentage": .2}, self.scene, "4")
        self.noise = self.image(1, 0)
        self.stars = self.image(2, 1)
        self.sky.update(starMap=self.stars, cloudTexture=self.noise)

    def asset(self, key, ext, text=None, importer=""):
        path = self.assets / f"Resource-{key}.{ext}"
        if text is not None:
            path.write_text(text, encoding="utf8")
        guid = f"{key:032x}"
        path.with_suffix("." + ext + ".meta").write_text(f"guid: {guid}\n" + importer)
        return guid

    def image(self, key, srgb):
        importer = f"TextureImporter:\n  mipmaps:\n    sRGBTexture: {srgb}\n"
        guid = self.asset(key, "png", importer=importer)
        Image.new("RGBA", (64, 32), (17 * key, 62, 109, 255)).save(self.assets / f"Resource-{key}.png")
        return dict(fileID=2800000, guid=guid)

    def surface(self, number, kind, declaration, **properties):
        shader = self.asset(number, "shader", '// test layer\nShader "' + declaration + '" {\n}\n')
        attrs = {"m_TexEnvs": [{k: {"m_Texture": v}} for k, v in properties.items()]}
        text = block(21, "Material", m_Shader=dict(fileID=48, guid=shader), m_SavedProperties=attrs)
        material = self.asset(number + 1, "mat", text)
        self.sky[kind] = ref(number)
        self.docs[str(number)] = Object("MeshRenderer", {"m_Materials": [dict(fileID=21, guid=material)]},
                                        self.scene, str(number))

    def desktop(self):
        prefix = "Distant Lands/Cozy/URP/Stylized "
        self.surface(10, "cloudMesh", prefix + "Clouds (COZY Desktop)")
        self.surface(20, "skyMesh", "RecoveryFallback/" + prefix + "Sky Desktop")
        self.surface(30, "fogMesh", prefix + "Fog (Desktop)", _FogVariationTexture=self.noise)

    def select(self):
        compiler = SimpleNamespace(project=Project(self.root), owners={"1": "node"}, docs=self.docs, output=self.output)
        service = Atmospheres(SimpleNamespace(compiler=compiler, roots={"node": "a"}, ancestry=lambda tr: [tr]), {})
        service.weather["a"] = {"effects": [dict(overrides={"cumulusCoverage": 2, "fogDensity": .35,
                                                            "cloudFilter": rgb(.25, .5, 1), "filterSaturation": -.4})]}
        return service

    def fog_weather(self, base, effects):
        self.desktop()

        def profile(key, **data):
            guid = self.asset(key, "asset", block(51, "MonoBehaviour", **data))
            return dict(fileID=51, guid=guid)

        self.docs["3"].data.update(defaultClouds=profile(60, fogDensity=base), fogDensity=3.25)
        fx = [profile(i, **item) for i, item in enumerate(effects, 70)]
        weather = dict(WeatherType=8, WeatherProf=profile(61, FX=[ref(0), *fx]))
        sky = profile(62, fogDensityMultiplier=dict(mode=1, floatVal=1.25))
        settings = dict(_weatherProfiles=[weather], _atmosphereProfiles=[dict(WeatherType=8, AtmosphereProf=sky)])
        self.docs["5"] = Object("MonoBehaviour", settings, self.scene, "5")
        (self.assets / "Season.cs").write_text("public enum Season { B, A = 8 }")
        compiler = SimpleNamespace(project=Project(self.root), owners={"1": "node"}, docs=self.docs, output=self.output)
        lights = SimpleNamespace(compiler=compiler, roots={"node": "a"}, ancestry=lambda tr: [tr])
        return Atmospheres(lights, {"weatherEnum": "Assets/Season.cs"})

    def test_fog_uses_default_clouds_and_sampled_multiplier_even_without_effects(self):
        service = self.fog_weather(dict(value=.75, overrideValue=0), [])
        layer, audit = service.select("a", {})
        fog = layer["material"]["fog"]
        self.assertEqual((fog["density"], fog["intensity"]), (.9375, .75))
        self.assertEqual(audit["fogComposition"]["contributions"], [])
        self.assertEqual(audit["fogComposition"]["defaultClouds"], dict(source="Assets/Resource-60.asset", fileID="51"))
        self.assertIn("Assets/Resource-60.asset", service.project.dependencies)
        self.assertIn("Assets/Resource-60.asset.meta", service.project.dependencies)

    def test_fog_samples_effect_curves_at_full_weight_and_clamps_each_enabled_contribution(self):
        def effect(value, end):
            curve = [dict(time=t, value=v, inSlope=0, outSlope=0) for t, v in ((0, 0), (2, end))]
            return dict(fogDensity=dict(overrideValue=1, value=value), transitionTimeModifier=dict(m_Curve=curve))

        disabled = dict(fogDensity=dict(overrideValue=0, value=-5))
        service = self.fog_weather(dict(value=3), [effect(4, 1.5), disabled, effect(-2, .5)])
        layer, audit = service.select("a", {})
        fog = layer["material"]["fog"]
        self.assertEqual((fog["density"], fog["intensity"]), (5.625, 4.5))
        report = audit["fogComposition"]
        self.assertEqual((report["base"], report["multiplier"]), (3, 1.25))
        self.assertEqual([(x["source"], x["value"], x["curveWeight"], x["after"]) for x in report["contributions"]],
                         [("Assets/Resource-70.asset", 4, .75, 5), ("Assets/Resource-72.asset", -2, .25, 4.5)])
        self.assertEqual(service.select("a", {}), (layer, audit))

    def test_fog_clamps_negative_density_before_adding_the_next_effect(self):
        def delta(value):
            curve = dict(m_Curve=[dict(time=1, value=1, inSlope=0, outSlope=0)])
            return dict(fogDensity=dict(overrideValue=1, value=value), transitionTimeModifier=curve)

        service = self.fog_weather(dict(value=.5), [delta(-2), delta(1)])
        layer, report = service.select("a", {})
        self.assertEqual([x["after"] for x in report["fogComposition"]["contributions"]], [0, 1])
        self.assertEqual(layer["material"]["fog"]["density"], 1.25)

    def test_missing_curve_on_enabled_effect_and_no_reset_reference(self):
        service = self.fog_weather(dict(value=.5), [dict(fogDensity=dict(overrideValue=1, value=-2))])
        with self.assertRaisesRegex(ValueError, "transitionTimeModifier"):
            service.select("a", {})
        self.docs["3"].data["defaultClouds"] = ref(0)
        self.docs["3"].data["fogDensity"] = 0
        layer, _ = service.select("a", {})
        self.assertEqual(layer["material"]["fog"]["density"], 0)

    def test_malformed_default_clouds_cannot_fall_back_to_transient_weather(self):
        service = self.fog_weather(dict(overrideValue=0), [])
        with self.assertRaisesRegex(ValueError, "fogDensity"):
            service.select("a", {})

    def dome(self, key, radius, *, mirrored=False):
        points = [(0, 1, 0), (1, 0, 0), (0, 0, 1), (-1, 0, 0), (0, 0, -1)]
        # The lower hemisphere has a seam and is not part of the lens.
        vertices = [(x, y, z, .4 + radius * x, .55 + radius * z * (-1 if mirrored else 1))
                    for x, y, z in points] + [(0, -1, 0, 4, 7)]
        channels = [dict(stream=0, offset=0, dimension=3, format=0), *[dict(dimension=0)] * 3,
                    dict(stream=0, offset=12, dimension=2, format=0)]
        stream = b"".join(struct.pack("<5f", *v) for v in vertices).hex()
        mesh = block(43, "Mesh", m_VertexData=dict(m_VertexCount=len(vertices), m_Channels=channels,
                                                 _typelessdata=stream))
        guid = self.asset(key, "asset", mesh)
        return dict(fileID=43, guid=guid)

    def test_independent_sky_and_cloud_domes_use_mesh_uv_and_parent_rotation(self):
        self.desktop()
        sphere = self.dome(55, .35)
        shell = self.dome(56, .23)
        path = self.assets / "Resource-11.mat"
        service = self.select()
        props = service.project.objects(path)["21"].data["m_SavedProperties"]
        props["m_Floats"] = [{"_AlphaCutoff": .27}, {"_AlphaCutoffEnable": 1}, {"_Cutoff": .78}]
        compiler = service.images.compiler
        self.docs["20"].data["m_GameObject"] = ref(2)
        self.docs["10"].data["m_GameObject"] = ref(3)
        compiler.owners.update({"2": "5", "3": "6"})
        compiler.components = {
            "2": {"MeshFilter": [Object("MeshFilter", {"m_Mesh": sphere}, self.scene, "7")]},
            "3": {"MeshFilter": [Object("MeshFilter", {"m_Mesh": shell}, self.scene, "8")]}}
        compiler.transforms = {
            "4": Object("Transform", {"m_LocalRotation": dict(x=0, y=1, z=0, w=1)}, self.scene, "4"),
            "5": Object("Transform", {"m_Father": ref(4), "m_LocalPosition": dict(x=33)}, self.scene, "5"),
            "6": Object("Transform", {"m_LocalScale": dict(x=7, y=7, z=7)}, self.scene, "6")}
        layer, audit = service.select("a", {})
        sky, clouds = (layer["material"][group] for group in ("sky", "clouds"))
        self.assertAlmostEqual(sky["domeRadius"], .35)
        self.assertAlmostEqual(sky["domeCenter"][0], .4)
        self.assertAlmostEqual(sky["domeCenter"][1], .45)
        self.assertAlmostEqual(sky["domeRotationDegrees"], -90, places=4)
        self.assertAlmostEqual(clouds["domeRadius"], .23)
        self.assertAlmostEqual(clouds["domeRotationDegrees"], 0, places=4)
        self.assertEqual(clouds["cutoff"], .27)
        self.assertNotIn("starTiling", sky)
        self.assertEqual(audit["skyLayers"]["skyMesh"]["dome"]["source"], "Assets/Resource-55.asset")
        self.assertEqual(audit["skyLayers"]["cloudMesh"]["dome"]["samples"], 5)
        self.assertLess(audit["skyLayers"]["cloudMesh"]["dome"]["maxUvError"], 1e-6)
        self.assertEqual(service.select("a", {})[0], layer)
        props["m_Floats"][1]["_AlphaCutoffEnable"] = 0
        self.assertNotIn("cutoff", service.select("a", {})[0]["material"]["clouds"])
        props["m_Floats"].append({"_ClippingThreshold": .15})
        self.assertEqual(service.select("a", {})[0]["material"]["clouds"]["cutoff"], .15)

    def test_mirrored_projection_does_not_turn_a_spherical_map_into_a_disc(self):
        self.desktop()
        ref_mesh = self.dome(57, .33, mirrored=True)
        service = self.select()
        compiler = service.images.compiler
        self.docs["20"].data["m_GameObject"] = ref(2)
        compiler.owners["2"] = "5"
        compiler.transforms = {"5": Object("Transform", {}, self.scene, "5")}
        compiler.components = {"2": {"MeshFilter": [Object("MeshFilter", {"m_Mesh": ref_mesh}, self.scene, "7")]}}
        layer, audit = service.select("a", {})
        self.assertNotIn("domeRadius", layer["material"]["sky"])
        self.assertNotIn("dome", audit["skyLayers"]["skyMesh"])
        self.assertIn("unsupported-sky-projection", {row["reason"] for row in service.project.warnings})

    def test_dome_and_star_frequency_limits_are_checked_independently(self):
        from unity_sky_material import checked_material
        patch = {"sky": {"domeCenter": [0, 1], "domeRadius": .3, "domeRotationDegrees": -360,
                          "starTiling": 3, "galaxyTiling": [2, 3, 4]},
                 "clouds": {"domeCenter": [.3, .6], "domeRotationDegrees": 360, "cutoff": 1}}
        self.assertEqual(checked_material(patch), patch)
        for group, key, invalid in (("sky", "domeCenter", [1]), ("sky", "domeRadius", -1),
                                    ("sky", "starTiling", 0), ("sky", "galaxyTiling", [1, 1, 65]),
                                    ("clouds", "domeRotationDegrees", 361), ("clouds", "cutoff", 1.01),
                                    ("clouds", "starTiling", 1)):
            with self.subTest(key=key), self.assertRaises(ValueError):
                checked_material({group: {key: invalid}})

    def test_shared_texture_encoding_and_weather_patch_preserve_original_ranges(self):
        self.desktop()
        service = self.select()
        before = deepcopy(self.sky)
        layer, audit = service.select("a", {})
        patch = layer["material"]
        self.assertEqual(patch["sky"]["stars"], [31, 8, 12])
        self.assertAlmostEqual(patch["sky"]["saturation"], .6)
        clouds = patch["clouds"]
        self.assertEqual((clouds["coverage"], clouds["mainScale"], clouds["cirrus"]), (2, 37, .4))
        self.assertEqual(layer["cloudColor"], [.6, .4, .1])
        self.assertEqual(clouds["filter"], [.25, .5, 1])
        self.assertEqual(patch["fog"]["distances"], [5, 8, 12, 35])
        self.assertEqual(patch["fog"]["color5"], [.7, .1, .9, .64])
        self.assertEqual((patch["fog"]["density"], patch["fog"]["intensity"]), (1.5, 1))
        settings = {}
        service.images.apply(settings)
        maps = settings["skyMaterial"]["maps"]
        self.assertFalse(maps["cloudTexture"]["srgb"])
        self.assertTrue(maps["starMap"]["srgb"])
        self.assertEqual(maps["fogVariationTexture"], maps["cloudTexture"])
        self.assertEqual(audit["skyImages"]["fogVariationTexture"]["origin"], "material")
        self.assertEqual(audit["skyImages"]["starMap"]["source"], "Assets/Resource-2.png")
        self.assertEqual(len(list(self.output.glob("*.png"))), 2)
        for slot, index in (("cloudTexture", 1), ("starMap", 2)):
            path = self.output / maps[slot]["asset"].removeprefix("assets:/")
            self.assertEqual(path.read_bytes(), (self.assets / f"Resource-{index}.png").read_bytes())
        owner = SimpleNamespace(runtime_config={"lightingScenarios": {"a": {"sky": layer}}})
        self.assertEqual(scenario_lighting(owner, "a")["sky"]["material"], patch)
        self.assertEqual(service.select("a", {})[0], layer)
        self.assertEqual(before, self.sky)

    def test_only_the_requested_material_table_can_affect_texture_resolution(self):
        self.desktop()
        service = self.select()
        path = self.assets / "Resource-31.mat"
        props = service.project.objects(path)["21"].data["m_SavedProperties"]
        props.update(m_Floats=[{"_Scale": 1}], m_Colors=[{"_Scale": rgb(.1, .1, .1)}])
        self.assertIn("fogVariationTexture", service.select("a", {})[1]["skyImages"])
        props["m_TexEnvs"].append({"_FogVariationTexture": {"m_Texture": self.stars}})
        with self.assertRaisesRegex(ValueError, "Duplicate saved material property"):
            service.select("a", {})

    def test_profile_texture_reference_wins_and_uses_native_image_only_once(self):
        self.desktop()
        profile = block(51, "MonoBehaviour", starMap=self.noise, gradientExponent=dict(mode=1, floatVal=1.32))
        self.asset(99, "asset", profile)
        service = self.select()
        service.weather["a"]["atmosphere"] = {"source": "Assets/Resource-99.asset", "fileID": "51"}
        layer, audit = service.select("a", {})
        self.assertEqual(layer["material"]["sky"]["exponent"], 1.32)
        self.assertEqual(audit["skyImages"]["starMap"]["origin"], "profile")
        self.assertEqual(len(list(self.output.glob("*.png"))), 1)

    def test_zero_power_resolves_to_the_horizon_without_clamping_or_losing_the_original(self):
        self.desktop()
        self.sky["gradientExponent"] = 0
        sphere = deepcopy(self.sky)
        layer, audit = self.select().select("a", {})
        self.assertEqual(layer["zenithColor"], [.6, .5, .4])
        self.assertEqual(layer["zenithColor"], layer["horizonColor"])
        self.assertNotIn("exponent", layer["material"]["sky"])
        self.assertEqual(audit["constantGradient"], {"exponent": 0, "zenith": [.2, .3, .1],
                                                     "horizon": [.6, .5, .4]})
        self.assertEqual(self.sky, sphere)
        self.sky["gradientExponent"] = -.01
        with self.assertRaisesRegex(ValueError, "exponent"):
            self.select().select("a", {})

    def test_unrelated_shader_keeps_the_existing_sky_and_has_no_image_outputs(self):
        self.surface(10, "skyMesh", "Other/Cozy/Stylized Sky Desktop")
        service = self.select()
        layer, _ = service.select("a", {})
        self.assertNotIn("material", layer)
        self.assertEqual(layer["cloudColor"], [.15, .2, .1])
        self.assertFalse(list(self.output.iterdir()))

    def test_cross_preset_image_drift_and_authored_ownership_are_checked(self):
        self.desktop()
        service = self.select()
        service.select("a", {})
        settings = {}
        service.images.apply(settings)
        original = deepcopy(settings["skyMaterial"])
        service.images.apply(settings, original)
        settings["skyMaterial"]["maxDimension"] = 128
        with self.assertRaisesRegex(ValueError, "skyMaterial"):
            service.images.apply(settings, original)
        self.assertEqual(settings["skyMaterial"]["maxDimension"], 128)
        self.sky["starMap"] = self.noise
        with self.assertRaisesRegex(ValueError, "sky image"):
            service.select("a", {})

    def test_missing_bound_images_and_invalid_sky_overrides_fail_explicitly(self):
        self.desktop()
        self.sky["starMap"] = dict(fileID=2800000, guid="e" * 32)
        with self.assertRaises(ValueError):
            self.select().select("a", {})
        for section, name, bad in (("sky", "stars", [0, 0, 257]), ("clouds", "coverage", 4.01),
                                   ("fog", "density", True), ("fog", "distances", [1, 2, 2, 4]),
                                   ("fog", "color2", [1, 2, 3, 1.1]), ("sky", "contrast", 1),
                                   ("maps", "starMap", "file"), ("sky", "value", float("nan"))):
            patch = {section: {name: bad}}
            table = {"a": {"sky": {"material": patch}}}
            with self.subTest(name=name), self.assertRaises(ValueError):
                scenario_lighting(SimpleNamespace(runtime_config={"lightingScenarios": table}), "a")
