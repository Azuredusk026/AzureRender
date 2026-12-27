"""Exercise Unity text material import with generated numeric fixtures."""
import base64
import io
import json
from pathlib import Path
import struct
import sys
import tempfile
from types import SimpleNamespace
import unittest

from PIL import Image
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_material import lightmap, material_slot
from unity_material_profiles import load_profiles
from unity_mesh import Model
from unity_source import Project


class UnityMaterialTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="uni-mat-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.output = self.root / "out"
        self.output.mkdir()
        self.model = Model()
        self.ref = {"fileID": "2100000", "guid": "a" * 32}

    def image_env(self, size=(2, 1), scale=(1, 1), offset=(0, 0)):
        path = self.assets / "channels.png"
        Image.new("RGBA", size, (31, 63, 127, 191)).save(path)
        guid = "b" * 32
        path.with_suffix(".png.meta").write_text("guid: " + guid)
        return {"m_Texture": {"fileID": 2800000, "guid": guid},
                "m_Scale": dict(zip("xy", scale)), "m_Offset": dict(zip("xy", offset))}

    def compiler(self, textures=None, floats=None, colors=None, **keywords):
        path = self.assets / "surface.mat"
        data = {"m_Name": "Test surface", "m_SavedProperties": {
            "m_TexEnvs": [{k: v} for k, v in (textures or {}).items()],
            "m_Floats": [{k: v} for k, v in (floats or {}).items()],
            "m_Colors": [{k: v} for k, v in (colors or {}).items()]}, **keywords}
        path.write_text("--- !u!21 &2100000\n" + yaml.safe_dump({"Material": data}))
        path.with_suffix(".mat.meta").write_text("guid: " + self.ref["guid"])
        return SimpleNamespace(project=Project(self.root), output=self.output, materials=[], lightmaps={})

    def pixel(self, slot):
        index = self.model.data["textures"][slot["index"]]["source"]
        uri = self.model.data["images"][index]["uri"]
        with Image.open(io.BytesIO(base64.b64decode(uri.split(",")[1]))) as image:
            return image.getpixel((0, 0))

    def test_channels_ramp_cutout_and_native_binding(self):
        env = self.image_env()
        compiler = self.compiler(dict.fromkeys(("_NormalMap", "_MaskMap", "_OcclusionMap", "_RampMap"), env),
                                 {"_BumpScale": .75, "_OcclusionStrength": .4, "_Cutoff": .33},
                                 m_ValidKeywords=["_ALPHATEST_ON", "_NORMALMAP"])
        index, (slot, identity) = material_slot(compiler, self.model, self.ref, 0)
        mat = self.model.data["materials"][index]
        self.assertEqual(mat["extras"]["azureSlotId"], slot)
        self.assertEqual((mat["alphaMode"], mat["alphaCutoff"]), ("MASK", .33))
        self.assertEqual(mat["normalTexture"]["scale"], .75)
        self.assertEqual(self.pixel(mat["normalTexture"]), (31, 63, 127, 191))
        self.assertEqual(self.pixel(mat["pbrMetallicRoughness"]["metallicRoughnessTexture"]), (63, 64, 31))
        self.assertEqual(self.pixel(mat["occlusionTexture"]), (63, 63, 63))
        self.assertEqual(mat["occlusionTexture"]["strength"], .4)
        profile = mat["extras"]["azureRenderMaterial"]
        self.assertEqual(self.pixel({"index": profile["diffuseRamp"]["texture"]}), (31, 63, 127, 191))
        self.assertEqual(compiler.project.warnings, [])
        path = self.output / f"material-{identity}.azurematerial"
        native = json.loads(path.read_text())
        self.assertEqual(native["typeId"], "azure.profile")
        self.assertEqual(len(native["textures"]), 4)

    def test_disabled_reflection_ignores_stale_metallic_and_gloss(self):
        stale = {"m_Texture": {"fileID": 2800000, "guid": "c" * 32}}
        compiler = self.compiler({"_MetallicGlossMap": stale},
                                 {"_UseReflection": 0, "_Metallic": "unused", "_Smoothness": "unused"})
        index, (_, identity) = material_slot(compiler, self.model, self.ref, 0)
        document = json.loads((self.output / f"material-{identity}.azurematerial").read_bytes())
        for surface in (self.model.data["materials"][index], document["surface"]["materials"][0]):
            pbr = surface["pbrMetallicRoughness"]
            self.assertEqual((pbr["metallicFactor"], pbr["roughnessFactor"]), (0, 1))
            self.assertNotIn("metallicRoughnessTexture", pbr)
        self.assertFalse(compiler.project.warnings)

    def test_disabled_reflection_preserves_packed_occlusion(self):
        compiler = self.compiler({"_MaskMap": self.image_env()},
                                 {"_UseReflection": 0, "_OcclusionStrength": .35})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        surface = self.model.data["materials"][index]
        self.assertEqual(self.pixel(surface["occlusionTexture"])[0], 63)
        self.assertEqual(surface["occlusionTexture"]["strength"], .35)
        self.assertNotIn("metallicRoughnessTexture", surface["pbrMetallicRoughness"])

    def test_enabled_reflection_keeps_properties_and_validates_switch(self):
        compiler = self.compiler(floats={"_UseReflection": 1, "_Metallic": .3, "_Smoothness": .8})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        pbr = self.model.data["materials"][index]["pbrMetallicRoughness"]
        self.assertEqual(pbr["metallicFactor"], .3)
        self.assertAlmostEqual(pbr["roughnessFactor"], .2)
        compiler = self.compiler(floats={"_UseReflection": .5})
        with self.assertRaisesRegex(ValueError, "_UseReflection"):
            material_slot(compiler, self.model, self.ref, 0)

    def test_disabled_reflection_prefers_explicit_occlusion(self):
        stale = {"m_Texture": {"fileID": 2800000, "guid": "c" * 32}}
        compiler = self.compiler({"_MaskMap": stale, "_OcclusionMap": self.image_env()}, {"_UseReflection": 0})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        self.assertEqual(self.pixel(self.model.data["materials"][index]["occlusionTexture"])[0], 63)
        self.assertEqual(compiler.materials[0]["mapped"]["_MaskMap"], "shadowed-alias")

    def test_implicit_blend_does_not_change_standard_opaque_materials(self):
        compiler = self.compiler(floats={"_Surface": 0, "_SrcBlend": 1, "_DstBlend": 10},
                                 colors={"_BaseColor": {"r": 1, "g": 1, "b": 1, "a": 0}})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        self.assertEqual(self.model.data["materials"][index]["alphaMode"], "OPAQUE")

    def test_transparent_writer_preserves_stencil_and_shader_queue(self):
        shader = self.assets / "Surface.shader"
        shader.write_text('// Tags { "Queue" = "Overlay" }\n/* Tags { "Queue" = "Background" } */\n'
                          'Shader "Test" { SubShader { Tags { "Queue" = "AlphaTest+10" } } }')
        shader.with_suffix(".shader.meta").write_text("guid: " + "e"*32)
        compiler = self.compiler(
            floats={"_Surface": 0, "_TransparentMode": 0, "_SrcBlend": 1, "_DstBlend": 10,
                    "_ZTest": 4, "_ZWrite": 1, "_StencilComp": 8, "_StencilRef": 31,
                    "_StencilReadMask": 127, "_StencilWriteMask": 63, "_StencilPass": 2},
            colors={"_BaseColor": {"r": 1, "g": 1, "b": 1, "a": 0}},
            m_CustomRenderQueue=-1, m_Shader={"fileID": 4800000, "guid": "e"*32})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        mat = self.model.data["materials"][index]
        self.assertEqual(mat["alphaMode"], "BLEND")
        self.assertEqual(mat["extras"]["azureRenderMaterial"]["materialStencil"], {
            "schemaVersion": 1, "reference": 31, "readMask": 127, "writeMask": 63, "queue": 2460,
            "compare": "always", "pass": "replace", "fail": "keep", "depthFail": "keep",
            "depthCompare": "less-or-equal", "depthWrite": True})
        self.assertIn("Assets/Surface.shader", compiler.project.dependencies)
        self.assertTrue(compiler.material_stencil)

    def test_additive_stencil_pass_survives_texture_remap_and_export(self):
        self.model.data["images"] = [{"uri": "other.png"}]
        self.model.data["textures"] = [{"source": 0}]
        compiler = self.compiler(
            floats={"_StencilComp": 3, "_StencilPass": 0, "_StencilRef": 31, "_StencilReadMask": 63,
                    "_AsUnlit": 1, "_ZWrite": 0, "_ZTest": 0, "_SrcBlend": 1, "_DstBlend": 1},
            colors={"_Color": {"r": .3, "g": .5, "b": .8, "a": 1}}, m_CustomRenderQueue=3120)
        index, (_, uid) = material_slot(compiler, self.model, self.ref, 0)
        mat = self.model.data["materials"][index]
        self.assertEqual(mat["alphaMode"], "BLEND")
        self.assertEqual(mat["pbrMetallicRoughness"]["baseColorFactor"], [1, 1, 1, 1])
        profile = mat["extras"]["azureRenderMaterial"]
        stencil, surface = profile["materialStencil"], profile["surface"]
        self.assertEqual((stencil["reference"], stencil["readMask"], stencil["queue"]), (31, 63, 3120))
        self.assertEqual((stencil["compare"], stencil["pass"], stencil["depthCompare"]), ("equal", "keep", "always"))
        self.assertFalse(stencil["depthWrite"])
        self.assertEqual(surface["tint"], [.3, .5, .8, 1])
        self.assertEqual(surface["composite"], "additive")
        self.assertEqual(surface["layers"][0]["texture"], 1)
        exported = json.loads((self.output / f"material-{uid}.azurematerial").read_bytes())
        original = exported["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
        self.assertEqual(original["surface"]["layers"][0]["texture"], 0)
        self.assertEqual(original["materialStencil"], stencil)
        self.assertTrue(compiler.material_stencil)

    def test_stencil_does_not_promote_opaque_or_unmasked_passes(self):
        for comp, src, dst, write in [(8, 1, 0, 1), (8, 1, 1, 0), (0, 1, 1, 0), (3, 1, 1, 1)]:
            compiler = self.compiler(floats={"_StencilComp": comp, "_StencilRef": 31, "_StencilPass": 0,
                                             "_SrcBlend": src, "_DstBlend": dst, "_AsUnlit": 1, "_ZWrite": write})
            index, _ = material_slot(compiler, self.model, self.ref, 0)
            mat = self.model.data["materials"][index]
            self.assertEqual(mat["alphaMode"], "OPAQUE")
            self.assertNotIn("materialStencil", mat["extras"]["azureRenderMaterial"])
            self.assertFalse(getattr(compiler, "material_stencil", False))

    def test_stencil_preserves_other_material_channels_without_promoting_incompatible_layers(self):
        reader = {"_StencilComp": 3, "_StencilPass": 0, "_StencilRef": 31,
                  "_SrcBlend": 1, "_DstBlend": 1, "_AsUnlit": 1, "_ZWrite": 0}
        compiler = self.compiler({"_ShadowColorLut": self.image_env((4, 2))}, reader)
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        profile = self.model.data["materials"][index]["extras"]["azureRenderMaterial"]
        self.assertIn("shadowColorLut", profile)
        self.assertNotIn("surface", profile)
        self.assertNotIn("materialStencil", profile)

    def test_stencil_rejects_unsupported_color_masks_and_blend_operations(self):
        for extra in ({"_ColorMask": 5}, {"_BlendOp": 2}):
            compiler = self.compiler(floats={"_Surface": 1, "_StencilComp": 8, "_StencilPass": 2,
                                             "_StencilRef": 31, "_SrcBlend": 5, "_DstBlend": 10, **extra})
            index, _ = material_slot(compiler, self.model, self.ref, 0)
            self.assertNotIn("materialStencil", self.model.data["materials"][index]["extras"]["azureRenderMaterial"])
            self.assertIn(next(iter(extra)), compiler.materials[-1]["unsupported"])

    def test_stencil_ranges_are_validated_before_writing_the_asset(self):
        for key, value in (("_StencilRef", 256), ("_StencilReadMask", -.5), ("_StencilWriteMask", -1)):
            compiler = self.compiler(floats={"_StencilComp": 3, "_StencilPass": 0, "_StencilRef": 31,
                                             "_SrcBlend": 1, "_DstBlend": 1, "_AsUnlit": 1, "_ZWrite": 0,
                                             key: value})
            with self.assertRaisesRegex(ValueError, key):
                material_slot(compiler, self.model, self.ref, 0)
        self.assertFalse(list(self.output.glob("*.azurematerial")))

    def test_custom_transparent_pass_requires_blend_state_and_partial_alpha(self):
        for src, dst, alpha, clip, expected in ((1, 10, 0, 0, "BLEND"), (5, 10, .7, 0, "BLEND"),
                                                (1, 10, .5, 1, "MASK"), (1, 10, 1, 0, "OPAQUE"),
                                                (1, 0, 0, 0, "OPAQUE"), (1, 1, .5, 0, "OPAQUE")):
            with self.subTest(src=src, dst=dst, alpha=alpha, clip=clip):
                compiler = self.compiler(floats={"_Surface": 0, "_AlphaClip": clip,
                                                 "_SrcBlend": src, "_DstBlend": dst, "_TransparentMode": 0},
                                         colors={"_BaseColor": {"r": 1, "g": 1, "b": 1, "a": alpha}})
                index, _ = material_slot(compiler, self.model, self.ref, 0)
                self.assertEqual(self.model.data["materials"][index]["alphaMode"], expected)

    def test_disabled_emission_does_not_light_baked_surfaces(self):
        compiler = self.compiler({"_EmissionMap": self.image_env()}, {"_UseEmission": 0},
                                 {"_EmissionColor": {"r": 4, "g": 2, "b": 1, "a": 1}})
        index, (_, identity) = material_slot(compiler, self.model, self.ref, 0)
        document = json.loads((self.output / f"material-{identity}.azurematerial").read_bytes())
        for surface in (self.model.data["materials"][index], document["surface"]["materials"][0]):
            self.assertNotIn("emissiveFactor", surface)
            self.assertNotIn("emissiveTexture", surface)
            self.assertNotIn("KHR_materials_emissive_strength", surface.get("extensions", {}))
        self.assertFalse(compiler.project.warnings)
        self.assertFalse(document["textures"])

    def test_explicit_emission_retains_hdr_strength(self):
        compiler = self.compiler({"_EmissionMap": self.image_env()}, {"_UseEmission": 1},
                                 {"_EmissionColor": {"r": 4, "g": 2, "b": 1, "a": 1}})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        surface = self.model.data["materials"][index]
        self.assertEqual(surface["emissiveFactor"], [1, .5, .25])
        self.assertEqual(surface["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"], 4)
        self.assertIn("emissiveTexture", surface)
        self.assertFalse(compiler.project.warnings)

    def test_emission_switch_is_explicit_and_binary(self):
        compiler = self.compiler(colors={"_EmissionColor": {"r": .25, "g": .1, "b": .5}})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        self.assertEqual(self.model.data["materials"][index]["emissiveFactor"], [.25, .1, .5])
        compiler = self.compiler(floats={"_UseEmission": .5})
        with self.assertRaisesRegex(ValueError, "_UseEmission"):
            material_slot(compiler, self.model, self.ref, 0)

    def test_profile_can_bind_custom_emission_switch(self):
        compiler = self.compiler(floats={"_Glow": 0}, colors={"_EmissionColor": {"r": 5, "g": 2, "b": 1}})
        path = self.root / "profiles.json"
        rule = {"material": self.ref, "class": "generic", "aliases": {"_Glow": "_UseEmission"}}
        path.write_text(json.dumps({"schemaVersion": 1, "rules": [rule]}), encoding="utf-8")
        compiler.project.material_profiles = load_profiles(path)
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        self.assertNotIn("emissiveFactor", self.model.data["materials"][index])
        self.assertFalse(compiler.project.warnings)

    def test_disabled_emission_skips_stale_map_reference(self):
        stale = {"m_Texture": {"fileID": 2800000, "guid": "c" * 32}}
        compiler = self.compiler({"_EmissionMap": stale}, {"_UseEmission": 0})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        self.assertNotIn("emissiveTexture", self.model.data["materials"][index])
        self.assertFalse(compiler.project.warnings)

    def test_metallic_gloss_smoothness_multiplier(self):
        compiler = self.compiler({"_MetallicGlossMap": self.image_env()}, {"_Smoothness": .5})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        pbr = self.model.data["materials"][index]["pbrMetallicRoughness"]
        self.assertEqual(self.pixel(pbr["metallicRoughnessTexture"]), (255, 160, 31))
        self.assertEqual(compiler.materials[0]["mapped"]["_Smoothness"], "metallicRoughnessTexture.G")

    def test_reports_once_remaps_per_model_and_preserves_slot_ids(self):
        env = self.image_env()
        compiler = self.compiler({"_BaseMap": env, "_MainTex": env}, {"_Blend": 0, "_Unknown": 1},
                                 m_ShaderKeywords="_ALPHABLEND_ON _UNHANDLED",
                                 m_ValidKeywords=["_UNHANDLED"], m_InvalidKeywords=["_OLD"])
        _, (_, identity) = material_slot(compiler, self.model, self.ref, 1)
        other = Model()
        other.data.update(images=[{"uri": "existing.png"}], textures=[{"source": 0}])
        for slot in (2, 3):
            index, binding = material_slot(compiler, other, self.ref, slot)
            self.assertEqual(binding, (f"unity-slot-{slot}", identity))
            mat = other.data["materials"][index]
            self.assertEqual(mat["alphaMode"], "BLEND")
            self.assertEqual(mat["pbrMetallicRoughness"]["baseColorTexture"], {"index": 1})
        self.assertEqual(len(other.data["textures"]), 2)
        self.assertEqual(len(compiler.materials), 1)
        row, = compiler.materials
        self.assertEqual(row["mapped"]["_MainTex"], "shadowed-alias")
        self.assertEqual(row["invalidKeywords"], ["_OLD"])
        self.assertEqual(set(row["unsupported"]), {"_Unknown", "keyword._UNHANDLED"})
        self.assertCountEqual([w["field"] for w in compiler.project.warnings], row["unsupported"])

    def test_surface_uv_bake_keeps_shared_geometry_and_uv1(self):
        compiler = self.compiler({"_BaseMap": self.image_env(scale=(2, 3), offset=(.25, .5))})
        index, (_, identity) = material_slot(compiler, self.model, self.ref, 0)
        uv = self.model.accessor([(.25, .75)], "VEC2")
        primitives = [{"attributes": {"TEXCOORD_0": uv, "TEXCOORD_1": uv}} for _ in range(3)]
        for prim in primitives[:2]:
            prim["material"] = index
        self.model.data["meshes"].append({"primitives": primitives})
        self.assertIsNone(lightmap(compiler, self.model, SimpleNamespace(data={})))
        baked = primitives[0]["attributes"]["TEXCOORD_0"]
        self.assertEqual(primitives[1]["attributes"]["TEXCOORD_0"], baked)
        self.assertEqual(primitives[2]["attributes"]["TEXCOORD_0"], uv)
        self.assertTrue(all(p["attributes"]["TEXCOORD_1"] == uv for p in primitives))
        view = self.model.data["bufferViews"][self.model.data["accessors"][baked]["bufferView"]]
        self.assertEqual(struct.unpack_from("<2f", self.model.buffer, view["byteOffset"]), (.75, -.25))
        self.assertNotIn("unityUVBake", self.model.data["materials"][index]["extras"])
        self.assertNotIn("unityUVBake", (self.output / f"material-{identity}.azurematerial").read_text())

    def test_mixed_transforms_invalid_lookup_and_conflicting_blend(self):
        a = self.image_env(size=(2, 2))
        b = dict(a, m_Scale={"x": 2, "y": 1})
        compiler = self.compiler({"_Ramp": a, "_BaseMap": a, "_BumpMap": b},
                                 {"_Surface": 1, "_Blend": 2, "_AlphaClip": 1})
        index, _ = material_slot(compiler, self.model, self.ref, 0)
        self.assertEqual(set(compiler.materials[0]["unsupported"]), {"_Ramp", "scaleOffset", "alphaMode", "_Blend"})
        mat = self.model.data["materials"][index]
        self.assertEqual(mat["alphaMode"], "MASK")
        self.assertNotIn("unityUVBake", mat["extras"])
        self.assertNotIn("diffuseRamp", mat["extras"]["azureRenderMaterial"])

    def test_missing_source_fails_and_explicit_empty_slot_is_preserved(self):
        compiler = self.compiler()
        self.assertEqual(material_slot(compiler, self.model, {"fileID": 0}, 0), (None, None))
        with self.assertRaisesRegex(ValueError, "Unresolved Unity GUID"):
            material_slot(compiler, self.model, dict(self.ref, guid="0" * 32), 1)
        self.assertEqual(compiler.materials, [])
