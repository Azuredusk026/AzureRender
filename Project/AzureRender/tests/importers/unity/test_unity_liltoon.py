"""Independent Unity material fixtures for shader discovery and lossless texture binding."""
from pathlib import Path
from types import SimpleNamespace
import json
import sys
import tempfile
import unittest

from PIL import Image
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_material import material_slot
from unity_mesh import Model
from unity_source import Project


MATERIAL = {"guid": "a" * 32, "fileID": 2100000}
SHADER = {"guid": "b" * 32, "fileID": 4800000}
MASKS = ("_ShadowBorderMask", "_ShadowColorTex", "_RimColorTex", "_RimShadeMask",
         "_BacklightColorTex", "_MatCapTex", "_ReflectionColorTex", "_OutlineTex")
SCALARS = ("_ShadowBorder", "_ShadowBlur", "_ShadowStrength", "_ShadowEnvStrength", "_ShadowReceive", "_ShadowMainStrength",
           "_LightMinLimit", "_LightMaxLimit", "_AsUnlit", "_RimBorder", "_RimBlur", "_RimFresnelPower",
           "_RimIndirRange", "_Shadow2ndBorder", "_Shadow3rdBlur", "_OutlineWidth")
COLORS = ("_Color", "_ShadowColor", "_Shadow2ndColor", "_Shadow3rdColor", "_RimColor",
          "_BacklightColor", "_MatCapColor", "_OutlineColor")


def rgba(values):
    return dict(zip("rgba", values))


class LilToonTests(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory(prefix="unity-toon-")
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.shader = self.asset("UnrelatedName.shader", SHADER)
        self.material = self.asset("Swatch.mat", MATERIAL)
        for i in (1, 2, 3):
            path = self.asset(f"{i}.png", {"guid": str(i) * 32})
            Image.new("RGBA", (2, 3), (i, 40, 80, 140)).save(path)

    def asset(self, name, ref):
        path = self.assets / name
        path.with_suffix(path.suffix + ".meta").write_text("guid: " + ref["guid"])
        return path

    @staticmethod
    def slot(i=1):
        return {"m_Texture": {"guid": str(i) * 32, "fileID": 2800000, "type": 3},
                "m_Scale": {"x": 1, "y": 1}, "m_Offset": {"x": 0, "y": 0}}

    def compile(self, saved, name="lilToon", *, material=None, model=None):
        self.shader.write_text('// Shader "NotReal"\n /* a comment */\n Shader "' + name + '" {\n}\n')
        fields = {"m_Shader": SHADER, "m_Name": "Swatch", "m_SavedProperties": saved, **(material or {})}
        self.material.write_text("--- !u!21 &2100000\n" + yaml.safe_dump({"Material": fields}))
        project = Project(self.root)
        compiler = SimpleNamespace(project=project, materials=[], output=self.root, sky_shell_materials=set())
        self.model = model or Model()
        _, (_, identity) = material_slot(compiler, self.model, MATERIAL, 0)
        self.project, self.report = project, compiler.materials[0]
        self.document = json.loads((self.root / f"material-{identity}.azurematerial").read_bytes())
        self.surface = self.document["surface"]["materials"][0]
        return self.surface["extras"].get("unityLilToon")

    def test_does_not_flatten_hdr_alpha_disabled_channels_or_extensions(self):
        floats = {key: i / 20 for i, key in enumerate(SCALARS)}
        floats.update(_UseShadow=1, _UseRim=0, _UseBacklight=1, _UseMatCap=1, _UseOutline=1,
                      _VendorExperimental=-.125)
        colors = {k: [.1, .2, (i + 1) / 16, .4] for i, k in enumerate(COLORS)}
        colors.update(_BaseColor=[.7, .8, .9, 1], _BacklightColor=[.5, 2.125, 1.5, 0])
        src = self.compile({"m_Floats": [{k: v} for k, v in floats.items()],
                            "m_Ints": [{"_VendorFlags": 37}],
                            "m_Colors": [{k: rgba(v)} for k, v in colors.items()]})
        self.assertIsNotNone(src)
        self.assertEqual(src["floats"], floats)
        self.assertEqual(src["integers"], {"_VendorFlags": 37})
        self.assertEqual(src["colors"], colors)
        factor = self.surface["pbrMetallicRoughness"]["baseColorFactor"]
        self.assertAlmostEqual(factor[0], .0100228256)
        self.assertAlmostEqual(factor[1], .0331047666)
        self.assertAlmostEqual(factor[2], .0051556684)
        self.assertEqual(factor[3], .4)
        self.assertEqual(src["shader"]["name"], "lilToon")
        self.assertEqual(src["shader"]["guid"], SHADER["guid"])
        self.assertIn("Assets/UnrelatedName.shader", self.project.dependencies)
        self.assertFalse(self.report["unsupported"])
        self.assertEqual(self.report["profile"]["matchedBy"], "lilToon")

    def test_native_toon_preserves_imported_texture_color_spaces(self):
        for i, flag in ((1, 1), (2, 0)):
            meta = self.assets / f"{i}.png.meta"
            meta.write_text(meta.read_text() + f"\nTextureImporter:\n  mipmaps:\n    sRGBTexture: {flag}\n")
        src = self.compile({"m_Floats": [{"_UseShadow": 1}, {"_UseRim": 1}],
                            "m_TexEnvs": [{"_ShadowBorderMask": self.slot()}, {"_RimColorTex": self.slot(2)}]})
        self.assertEqual(src["textures"]["_ShadowBorderMask"]["colorSpace"], "srgb")
        native = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertEqual(native["textureColorSpaces"], {"shadowBorderMask": "srgb", "rimColorTex": "linear"})
        self.assertIn("Assets/1.png.meta", self.project.dependencies)

    def test_ambiguous_texture_encoding_is_rejected(self):
        meta = self.assets / "1.png.meta"
        meta.write_text(meta.read_text() + "\nTextureImporter:\n  sRGBTexture: 0\n  mipmaps:\n    sRGBTexture: 1\n")
        with self.assertRaisesRegex(ValueError, "texture encoding"):
            self.compile({"m_TexEnvs": [{"_ShadowBorderMask": self.slot()}]})

    def test_all_bound_slots_have_original_uv_and_remapped_model_indices(self):
        mask = dict(self.slot(2), m_Scale={"x": -.5, "y": 2}, m_Offset={"x": .7, "y": -.2})
        saved = {"m_TexEnvs": [{"_BaseMap": self.slot(3)}, {"_MainTex": self.slot()},
                               {"_Empty": {"m_Texture": {"fileID": 0}}},
                               *[{key: mask} for key in MASKS], {"_Extra": self.slot(2)}]}
        model = Model()
        model.data.update(images=[{"uri": "first"}], textures=[{"source": 0}])
        src = self.compile(saved, "Hidden/lilToonCutout", model=model)
        self.assertIsNotNone(src)
        self.assertEqual(self.surface["alphaMode"], "MASK")
        self.assertEqual(len(self.document["textures"]), 3)
        bindings = src["textures"]
        self.assertEqual(set(bindings), {"_BaseMap", "_MainTex", "_Extra", *MASKS})
        base = self.surface["pbrMetallicRoughness"]["baseColorTexture"]["index"]
        self.assertEqual(base, bindings["_MainTex"]["index"])
        self.assertNotEqual(base, bindings["_BaseMap"]["index"])
        merged = model.data["materials"][0]["extras"]["unityLilToon"]["textures"]
        for key in MASKS:
            slot = bindings[key]
            self.assertEqual(slot["scale"], [-.5, 2])
            self.assertEqual(slot["offset"], [.7, -.2])
            self.assertEqual(slot["fileID"], "2800000")
            self.assertEqual(slot["guid"], "2" * 32)
            self.assertEqual(slot["source"], "Assets/2.png")
            self.assertEqual(slot["index"], bindings["_Extra"]["index"])
            self.assertEqual(merged[key]["index"], slot["index"] + 1)
        self.assertEqual(self.report["scaleOffset"], {"baseColorTexture": [1, 1, 0, 0]})

    def test_transparent_variants_use_the_active_shader_even_with_stale_urp_fields(self):
        src = self.compile({"m_Floats": [{"_Surface": 0}, {"_AlphaClip": 1}],
                            "m_Colors": [{"_Color": rgba([1, 1, 1, .2])}]}, "Hidden/lilToonTransparent")
        self.assertIsNotNone(src)
        self.assertEqual(self.surface["alphaMode"], "BLEND")
        self.assertEqual(self.surface["pbrMetallicRoughness"]["baseColorFactor"][3], .2)

    def test_fake_keywords_and_a_similar_name_do_not_promote_other_shaders(self):
        for name in ("NotlilToon", "Custom/lilToonish", "Standard"):
            with self.subTest(name=name):
                self.assertIsNone(self.compile({"m_Floats": [{"_UseRim": 1}]}, name))
                self.assertTrue(any(w["field"] == "m_Shader" for w in self.project.warnings))

    def test_variant_overrides_do_not_erase_other_inherited_properties(self):
        parent = {"guid": "f" * 32, "fileID": 2100000}
        saved = {"m_Floats": [{"_UseRim": 1}, {"_LightMaxLimit": .7}],
                 "m_TexEnvs": [{"_ShadowBorderMask": self.slot(1)}, {"_OutlineTex": self.slot(2)}]}
        self.asset("Parent.mat", parent).write_text("--- !u!21 &2100000\n" + yaml.safe_dump(
            {"Material": {"m_Shader": SHADER, "m_SavedProperties": saved}}))
        record = self.compile({"m_Floats": [{"_UseRim": 0}],
                               "m_TexEnvs": [{"_OutlineTex": {"m_Texture": {"fileID": 0}}}]},
                              material={"m_Shader": {"fileID": 0}, "m_Parent": parent})
        self.assertEqual(record["floats"], {"_UseRim": 0, "_LightMaxLimit": .7})
        self.assertEqual(list(record["textures"]), ["_ShadowBorderMask"])
        self.assertIn("Assets/Parent.mat", self.project.dependencies)
        with self.assertRaisesRegex(ValueError, "Cyclic"):
            self.compile({}, material={"m_Parent": MATERIAL})

    def test_keeps_disabled_images_and_scalar_names_that_resemble_gltf_keys(self):
        src = self.compile({"m_Ints": [{"index": 79}, {"texture": 2}],
                            "m_Floats": [{"_UseBumpMap": 0}, {"_UseEmission": 0}],
                            "m_TexEnvs": [{"_EmissionMap": self.slot(1)}, {"_BumpMap": self.slot(2)}]})
        self.assertNotIn("normalTexture", self.surface)
        self.assertNotIn("emissiveTexture", self.surface)
        self.assertEqual(set(src["textures"]), {"_BumpMap", "_EmissionMap"})
        self.assertEqual(self.model.data["materials"][0]["extras"]["unityLilToon"], src)

    def test_native_groups_follow_switches_not_dormant_values(self):
        src = self.compile({
            "m_Floats": [{"_UseShadow": 1, "_ShadowBorder": .6, "_Shadow3rdBlur": .2, "_ShadowMainStrength": .25,
                          "_ShadowReceive": .3, "_Shadow2ndReceive": .4, "_Shadow3rdReceive": .5,
                          "_UseRim": 1, "_RimIndirRange": .8, "_RimFresnelPower": 3.5,
                          "_UseBacklight": 0, "_BacklightDirectivity": 7, "_UseOutline": 0, "_OutlineWidth": 12,
                          "_UseMatCap": 1, "_MatCapBlendMode": 3, "_UseReflection": 1, "_SpecularToon": 1,
                          "_LightMaxLimit": .72, "_LightMinLimit": .1, "_AsUnlit": .25}],
            "m_Colors": [{"_ShadowAOShift": rgba([2, -.1, 3, -.2]), "_ShadowAOShift2": rgba([4, -.3, 1, 0]),
                          "_Shadow2ndColor": rgba([.5, .7, .8, .9]), "_Shadow3rdColor": rgba([.2, .3, .4, .5]),
                          "_BacklightColor": rgba([1, 0, 0, 1])}],
            "m_TexEnvs": [{key: self.slot(2)} for key in MASKS]})
        toon = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertEqual(toon["shadowMaskScale"], [2, 3, 4])
        self.assertEqual(toon["shadowMainStrength"], .25)
        self.assertEqual(toon["shadowMaskBias"], [-.1, -.2, -.3])
        self.assertEqual(toon["shadow2ndColor"], [.5, .7, .8, .9])
        self.assertEqual(toon["shadow3rdColor"], [.2, .3, .4, .5])
        self.assertEqual([toon[f"shadow{level}Receive"] for level in ("", "2nd", "3rd")], [.3, .4, .5])
        self.assertEqual(toon["rimIndirRange"], .8)
        self.assertEqual(toon["lightMaxLimit"], .72)
        self.assertEqual(toon["asUnlit"], .25)
        self.assertEqual(toon["matcapBlendMode"], "multiply")
        self.assertIs(toon["specularToon"], True)
        self.assertFalse(any(key.startswith(("rimShade", "backlight", "outline")) for key in toon))
        self.assertEqual(toon["rimColorTex"], src["textures"]["_RimColorTex"]["index"])
        self.assertNotIn("shadowColorTex", toon)
        self.assertIn("_ShadowColorTex", self.report["profile"]["unboundTextures"])

    def test_coverage_retains_zero_fraction_and_absent_aa(self):
        for strength in (None, 0, .58, 1):
            with self.subTest(strength=strength):
                data = {} if strength is None else {"_AAStrength": strength}
                self.compile({"m_Floats": [data]})
                native = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
                self.assertNotIn("aAStrength", native)
                if strength is None:
                    self.assertNotIn("aaStrength", native)
                else:
                    self.assertEqual(native["aaStrength"], strength)
                    self.assertIn("aaStrength", self.report["profile"]["nativeFields"])

    def test_backface_masks_are_separate_switches_and_require_their_light_group(self):
        for rim, through in ((0, 0), (1, 0), (0, 1), (1, 1)):
            with self.subTest(rim=rim, through=through):
                inputs = {"_UseRim": 1, "_UseBacklight": 1, "_RimBackfaceMask": rim,
                          "_BacklightBackfaceMask": through}
                source = self.compile({"m_Floats": [inputs]})
                self.assertEqual(source["floats"], inputs)
                native = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
                self.assertIs(native["rimBackfaceMask"], bool(rim))
                self.assertIs(native["backlightBackfaceMask"], bool(through))
        inputs = {"_UseRim": 0, "_UseBacklight": 0, "_RimBackfaceMask": 1, "_BacklightBackfaceMask": 1}
        source = self.compile({"m_Floats": [inputs]})
        self.assertEqual(source["floats"], inputs)
        native = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertFalse(any(k.endswith("BackfaceMask") for k in native))

    def test_unsupported_aa_or_mask_keeps_original_without_truncation(self):
        for key, val in (("_AAStrength", 1.01), ("_AAStrength", -.1),
                         ("_RimBackfaceMask", .51), ("_BacklightBackfaceMask", .49)):
            with self.subTest(key=key, val=val):
                source = self.compile({"m_Floats": [{"_UseRim": 1, "_UseBacklight": 1, key: val}]})
                self.assertEqual(source["floats"][key], val)
                self.assertNotIn("stylizedToon", self.surface["extras"]["azureRenderMaterial"])
                self.assertIn(key, self.report["profile"]["surfaceFallback"])

    def test_enabled_matcap_without_image_and_independent_specular_and_reflection(self):
        for specular in (0, 1):
            with self.subTest(specular=specular):
                self.compile({"m_Floats": [{"_UseMatCap": 1, "_MatCapEnableLighting": .31,
                                           "_MatCapMainStrength": .63, "_UseReflection": 1,
                                           "_ApplySpecular": specular, "_ApplyReflection": 1 - specular,
                                           "_UseShadow": 1, "_BackfaceForceShadow": .4, "_ShadowPostAO": 0}]})
                toon = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
                self.assertIs(toon["matcapEnabled"], True)
                self.assertNotIn("matcapTex", toon)
                self.assertEqual(toon["matcapEnableLighting"], .31)
                self.assertEqual(toon["matcapMainStrength"], .63)
                self.assertIs(toon["applySpecular"], bool(specular))
                self.assertIs(toon["applyReflection"], not specular)
                self.assertEqual(toon["backfaceForceShadow"], .4)
                self.assertIs(toon["shadowPostAO"], False)

    def test_dormant_reflection_and_matcap_values_remain_source_only(self):
        data = {"_UseReflection": 0, "_ApplySpecular": 1, "_ApplyReflection": 0, "_UseMatCap": 0,
                "_MatCapEnableLighting": 1, "_MatCapMainStrength": .2, "_UseShadow": 1, "_ShadowPostAO": 1}
        source = self.compile({"m_Floats": [data], "m_TexEnvs": [{"_MatCapTex": self.slot()}]})
        self.assertEqual(source["floats"], data)
        self.assertIn("_MatCapTex", source["textures"])
        toon = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertIs(toon["shadowPostAO"], True)
        self.assertFalse(any(key.startswith(("matcap", "apply")) for key in toon))

    def test_non_boolean_shader_toggle_is_reported_without_reinterpreting_it(self):
        source = self.compile({"m_Floats": [{"_UseReflection": 1, "_ApplySpecular": .75}]})
        self.assertEqual(source["floats"]["_ApplySpecular"], .75)
        self.assertIn("_ApplySpecular", self.report["profile"]["surfaceFallback"])
        self.assertNotIn("stylizedToon", self.surface["extras"]["azureRenderMaterial"])

    def test_all_native_texture_indices_survive_merging_and_baked_surfaces_stay_exclusive(self):
        from unity_stylized_toon import TEXTURE_SLOTS, for_lightmap
        model = Model()
        model.data.update(images=[{"uri": "first"}], textures=[{"source": 0}])
        saved = {"m_Floats": [{"_Use" + group: 1} for group in
                              ("Shadow", "Backlight", "Rim", "RimShade", "MatCap", "Outline", "Reflection")]
                             + [{"_OutlineWidth": .3}],
                 "m_TexEnvs": [{key: self.slot(i % 2 + 1)} for i, key in enumerate(MASKS)]}
        self.compile(saved, "Hidden/lilToonCutoutOutline", model=model)
        src = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
        merged = self.model.data["materials"][0]
        target = merged["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertEqual(set(TEXTURE_SLOTS), set(src) & set(TEXTURE_SLOTS))
        self.assertEqual(len(TEXTURE_SLOTS), 7)
        for key in TEXTURE_SLOTS:
            self.assertEqual(target[key], src[key]+1)
        self.assertEqual(target["outlineWidth"], .3)
        self.assertTrue(for_lightmap(merged))
        self.assertFalse(for_lightmap(merged))
        self.assertNotIn("stylizedToon", merged["extras"]["azureRenderMaterial"])
        self.assertEqual(merged["extras"]["unityLilToon"]["floats"]["_UseOutline"], 1)

    def test_emission_and_baked_diffuse_share_the_toon_surface_when_slots_are_free(self):
        from unity_stylized_toon import for_lightmap
        self.compile({"m_Floats": [{"_UseEmission": 1}, {"_UseShadow": 1}],
                      "m_Colors": [{"_EmissionColor": rgba([2, 1, .5, 1])}],
                      "m_TexEnvs": [{"_EmissionMap": self.slot()}, {"_ShadowBorderMask": self.slot(2)}]})
        material = self.surface
        self.assertFalse(for_lightmap(material))
        self.assertIn("shadowBorderMask", material["extras"]["azureRenderMaterial"]["stylizedToon"])
        self.assertAlmostEqual(material["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"],
                               2 ** 2.2)
        self.assertIn("emissiveTexture", material)
        self.assertNotIn("_EmissionMap", self.report["profile"]["unboundTextures"])

    def test_linear_factors_preserve_alpha_and_hdr_reflection(self):
        src = self.compile({"m_Floats": [{"_UseReflection": 1}, {"_UseEmission": 1}, {"_EmissionBlend": .5}],
                            "m_Colors": [{"_Color": rgba([.5, .01, 1., .25])},
                                         {"_ReflectionColor": rgba([1.5, 1.25, .8, .4])},
                                         {"_EmissionColor": rgba([1, .5, 0, .6])}]})
        self.assertEqual(src["colors"]["_Color"], [.5, .01, 1, .25])
        self.assertAlmostEqual(self.surface["pbrMetallicRoughness"]["baseColorFactor"][1], .01 / 12.92)
        self.assertAlmostEqual(self.surface["emissiveFactor"][1], .3 * .21404114)
        self.assertAlmostEqual(self.surface["emissiveFactor"][0], .3)
        toon = self.surface["extras"]["azureRenderMaterial"]["stylizedToon"]
        self.assertEqual(toon["reflectionColor"], [1.5, 1.25, .8, .4])

    def test_transmission_slot_conflict_and_out_of_range_colors_remain_lossless(self):
        for shader, props, reason in (
                ("Hidden/lilToonTransparent", {}, "blend"),
                ("lilToon", {"m_Floats": [{"_UseEmission": 1}, {"_UseOutline": 1}, {"_OutlineWidth": .1}],
                             "m_TexEnvs": [{"_OutlineTex": self.slot()}],
                             "m_Colors": [{"_EmissionColor": rgba([1, 1, 1, 1])}]}, "emission"),
                ("lilToon", {"m_Floats": [{"_UseReflection": 1}],
                             "m_Colors": [{"_ReflectionColor": rgba([17, 1, 1, 1])}]}, "_ReflectionColor")):
            self.compile(props, shader)
            extra = self.surface["extras"]
            self.assertNotIn("stylizedToon", extra["azureRenderMaterial"])
            self.assertIn(reason, self.report["profile"]["surfaceFallback"])
            self.assertIn("unityLilToon", extra)

    def test_baked_draw_has_a_separate_editable_override_and_keeps_the_source_textures(self):
        from unity_stylized_toon import bind_baked
        self.compile({"m_Floats": [{"_UseRimShade": 1}],
                      "m_TexEnvs": [{"_MainTex": self.slot()}, {"_RimShadeMask": self.slot(2)}]})
        source = Path(self.report["asset"]).stem.removeprefix("material-")
        slots = {"baked": source, "dynamic": source}
        bind_baked(self.root, slots, {"baked"})
        self.assertEqual(slots["dynamic"], source)
        self.assertNotEqual(slots["baked"], source)
        baked = self.root / ("material-" + slots["baked"] + ".azurematerial")
        doc = json.loads(baked.read_bytes())
        self.assertEqual(doc["textures"], self.document["textures"])
        self.assertNotIn("stylizedToon", doc["surface"]["materials"][0]["extras"]["azureRenderMaterial"])
        self.assertIn("stylizedToon", self.surface["extras"]["azureRenderMaterial"])
        previous = dict(slots)
        bind_baked(self.root, slots, {"baked"})
        self.assertEqual(slots, previous)
        baked.with_suffix(".azurematerial.azmeta").write_text("{}")
        with self.assertRaisesRegex(ValueError, "identity"):
            bind_baked(self.root, {"baked": source}, {"baked"})

    def refresh_fixture(self):
        from hashlib import sha256
        from unity_source import write_json
        self.compile({"m_TexEnvs": [{"_MainTex": self.slot()}],
                      "m_Floats": [{"_UseShadow": 1}, {"_ShadowStrength": .4}]})
        # A previously published glTF with the same geometry and a baked variant.
        base = self.model.data
        base["meshes"] = [{"primitives": [{"material": 0, "attributes": {"POSITION": 0}}]}]
        original = self.root / "rig.gltf"
        write_json(original, base)
        base["materials"][0]["extras"]["azureLightmap"] = {"texture": 0, "schemaVersion": 1}
        alt = self.root / "baked.gltf"
        write_json(alt, base)
        write_json(self.root / "alt.azurelevel", {"resources": [{"id": "model", "asset": "assets:/baked.gltf"}]})
        mat = self.root / self.report["asset"][8:]
        outputs = {"assets/" + p.name: sha256(p.read_bytes()).hexdigest() for p in [mat, original, alt]}
        report = {"materials": [self.report], "outputs": outputs,
                  "bindings": [{"mesh": original.name, "node": "model", "transform": "1", "materialSlots": 1}],
                  "lightmapScenarios": [{"variants": [{"level": "assets:/alt.azurelevel"}]}]}
        renderer = SimpleNamespace(data={"m_Materials": [MATERIAL], "m_CastShadows": 0})
        compiler = SimpleNamespace(output=self.root, project=Project(self.root),
                                   transforms={"1": SimpleNamespace(data={"m_GameObject": {"fileID": 42}})},
                                   components={"42": {"MeshRenderer": [renderer]}})
        saved = {"m_TexEnvs": [{"_MainTex": self.slot()}, {"_ShadowBorderMask": self.slot(2)}],
                 "m_Floats": [{"_UseShadow": 1}, {"_ShadowStrength": .8}]}
        src = {"m_Shader": SHADER, "m_Name": "Swatch", "m_SavedProperties": saved}
        self.material.write_text("--- !u!21 &2100000\n" + yaml.safe_dump({"Material": src}))
        return compiler, report, original, alt, mat

    def set_sampling(self, i, mip, wrap=0):
        meta = self.assets / f"{i}.png.meta"
        source = {"TextureImporter": {
            "mipmaps": {"enableMipMap": mip},
            "textureSettings": {"filterMode": 1, "wrapU": wrap, "wrapV": wrap, "aniso": 1, "mipBias": 0},
        }}
        meta.write_text("guid: " + str(i) * 32 + "\n" + yaml.safe_dump(source))
        return meta

    def test_direct_and_standalone_materials_share_source_sampling_per_view_of_identical_bytes(self):
        (self.assets / "2.png").write_bytes((self.assets / "1.png").read_bytes())
        self.set_sampling(1, 0)
        self.set_sampling(2, 1, 1)
        self.compile({"m_TexEnvs": [{"_MainTex": self.slot()}, {"_ShadowColorTex": self.slot(2)}]})
        names = [row["uri"] for row in self.model.data["images"]]
        self.assertEqual(len(set(names)), 2)
        ids = set()
        for index, name in enumerate(names):
            self.assertEqual(Path(name).name, name)
            self.assertEqual((self.root / name).read_bytes(), (self.assets / "1.png").read_bytes())
            meta = json.loads((self.root / (name + ".azmeta")).read_bytes())
            ids.add(meta["id"])
            self.assertEqual(self.document["textures"][str(index)]["asset"], meta["id"])
            policy = meta["settings"]["texture"]
            self.assertNotIn("colorSpace", policy)
            self.assertEqual(policy["mipPolicy"], ("none", "generate")[index])
            self.assertEqual(policy["wrapV"], ("repeat", "clamp")[index])
            self.assertEqual(policy["anisotropy"], 1)
        self.assertEqual(len(ids), 2)

    def test_first_refresh_accepts_recorded_sampler_and_preserves_unrelated_settings(self):
        from hashlib import sha256
        from unity_surface_refresh import refresh_surfaces
        self.set_sampling(1, 0)
        c, report, _, _, _ = self.refresh_fixture()
        name = self.model.data["images"][0]["uri"]
        self.assertIn(name, report["materials"][0].get("imageSamplers", {}))
        path = self.root / (name + ".azmeta")
        values = json.loads(path.read_bytes())
        values["settings"]["extra"] = {"stable": 1}
        path.write_text(json.dumps(values))
        report["outputs"]["assets/" + path.name] = sha256(path.read_bytes()).hexdigest()
        self.set_sampling(1, 1)
        c.project = Project(self.root)
        refresh_surfaces(c, report)
        current = json.loads(path.read_bytes())["settings"]
        self.assertEqual(current["extra"], {"stable": 1})
        self.assertEqual(current["texture"]["mipPolicy"], "generate")

    def test_refresh_rejects_unowned_sampling_and_writes_nothing(self):
        from hashlib import sha256
        from unity_surface_refresh import refresh_surfaces
        c, report, original, _, mat = self.refresh_fixture()
        path, = self.root.glob("image-*.png.azmeta")
        values = json.loads(path.read_bytes())
        values["settings"]["texture"] = {"anisotropy": 8}
        path.write_text(json.dumps(values))
        report["outputs"]["assets/" + path.name] = sha256(path.read_bytes()).hexdigest()
        self.set_sampling(1, 1)
        c.project = Project(self.root)
        before = [p.read_bytes() for p in (path, original, mat)]
        with self.assertRaisesRegex(ValueError, "unowned texture"):
            refresh_surfaces(c, report)
        self.assertEqual(before, [p.read_bytes() for p in (path, original, mat)])

    def test_refresh_detects_a_sampler_only_edit_and_protects_locally_modified_metadata(self):
        from unity_surface_refresh import refresh_surfaces
        c, report, original, _, _ = self.refresh_fixture()
        refresh_surfaces(c, report)
        before = original.read_bytes()
        meta = self.set_sampling(1, 0)
        c.project = Project(self.root)
        options = refresh_surfaces(c, report, dry_run=True)["samplers"]
        name, = options
        path = self.root / (name + ".azmeta")
        self.assertEqual(json.loads(path.read_bytes())["settings"], {})
        self.assertEqual(options[name]["mipPolicy"], "none")
        c.project = Project(self.root)
        refresh_surfaces(c, report)
        self.assertEqual(original.read_bytes(), before)
        self.assertEqual(json.loads(path.read_bytes())["settings"], {"texture": options[name]})
        self.assertIn(meta.relative_to(self.root).as_posix(), report["sourceMaterials"]["inputs"])
        self.set_sampling(1, 1, 2)
        c.project = Project(self.root)
        changed = refresh_surfaces(c, report)
        self.assertEqual(changed["samplers"][name]["mipPolicy"], "generate")
        self.assertEqual(changed["samplers"][name]["wrapU"], "mirror")
        self.assertEqual(original.read_bytes(), before)
        edited = path.read_bytes() + b"\n"
        path.write_bytes(edited)
        c.project = Project(self.root)
        with self.assertRaisesRegex(ValueError, "modified"):
            refresh_surfaces(c, report)
        self.assertEqual(path.read_bytes(), edited)

    def test_source_refresh_rebinds_both_surfaces_and_preserves_atlas_indices(self):
        from unity_surface_refresh import refresh_surfaces
        c, report, original, alt, mat = self.refresh_fixture()
        refresh_surfaces(c, report)
        single = json.loads(mat.read_bytes())
        self.assertEqual(len(single["textures"]), 2)
        doc = json.loads(original.read_bytes())
        prim = doc["meshes"][0]["primitives"][0]
        self.assertFalse(prim["extras"]["azureCastShadows"])
        self.assertEqual(prim["attributes"], {"POSITION": 0})
        detail = doc["materials"][0]["extras"]
        native = detail["azureRenderMaterial"]["stylizedToon"]
        self.assertEqual(native["shadowStrength"], .8)
        slot = native["shadowBorderMask"]
        self.assertEqual(slot, detail["unityLilToon"]["textures"]["_ShadowBorderMask"]["index"])
        uri = doc["images"][doc["textures"][slot]["source"]]["uri"]
        self.assertTrue((self.root / uri).is_file())
        baked = json.loads(alt.read_bytes())["materials"][0]["extras"]
        self.assertIn("stylizedToon", baked["azureRenderMaterial"])
        self.assertEqual(baked["azureLightmap"]["texture"], 0)
        self.assertEqual(report["sourceMaterials"]["bakedSlots"], {"model": ["unity-slot-0"]})
        self.assertEqual(report["sourceMaterials"]["models"], 2)
        before = [f.read_bytes() for f in [original, alt, mat]]
        refresh_surfaces(c, report)
        self.assertEqual(before, [f.read_bytes() for f in [original, alt, mat]])

    def test_source_refresh_rejects_drift_before_any_asset_is_published(self):
        from unity_surface_refresh import refresh_surfaces
        c, report, original, alt, mat = self.refresh_fixture()
        alt.write_text("{}")
        snapshots = {f: f.read_bytes() for f in self.root.iterdir() if f.is_file()}
        with self.assertRaisesRegex(ValueError, "modified"):
            refresh_surfaces(c, report)
        self.assertEqual(snapshots, {f: f.read_bytes() for f in self.root.iterdir() if f.is_file()})
        with self.assertRaisesRegex(ValueError, "asset"):
            report["bindings"][0]["mesh"] = "../rig.gltf"
            refresh_surfaces(c, report)

    def test_rejects_nonfinite_values_ambiguous_fields_and_missing_assets(self):
        for saved, error in [({"m_Floats": [{"_ShadowStrength": "NaN"}]}, "_ShadowStrength"),
                             ({"m_Ints": [{"_Flag": "1.2"}]}, "_Flag"),
                             ({"m_Colors": [{"_Color": rgba([1, 1, "Inf", 1])}]}, "_Color"),
                             ({"m_Floats": [{"_UseRim": 1}, {"_UseRim": 0}]}, "_UseRim"),
                             ({"m_TexEnvs": [{"_OutlineTex": self.slot(9)}]}, "_OutlineTex"),
                             ({"m_TexEnvs": [{"_RimShadeMask": dict(self.slot(), m_Scale={"y": "inf"})}]},
                              "_RimShadeMask")]:
            with self.subTest(saved=saved), self.assertRaisesRegex(ValueError, error):
                self.compile(saved)
        self.assertEqual(list(self.root.glob("*.azurematerial")), [])
