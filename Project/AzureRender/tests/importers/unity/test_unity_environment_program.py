"""Synthetic Shader Graph programs and source properties, independent of project names and registers."""
from pathlib import Path
from types import SimpleNamespace
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

NAMES = {"cb3[7]": "_MainLightColor", "cb4[13]": "_Color", "cb4[11].w": "_Fade",
         "cb4[8].x": "_SunlightScaler", "cb4[9].z": "_SunColorMultiply"}
TEX = {"t9": "_MainTex", "t3": "_Emission"}
VERTEX = ["// TEXCOORD 0 xyzw 1 NONE float xyzw", "// COLOR 0 xyzw 6 NONE float xyzw",
          "mov o1.xyzw, v1.xyzw", "mov o5.xyzw, v6.xyzw"]
SAMPLE = "sample_b r7.xyzw, v1.xyxx, t9.xyzw, s2, cb3[0].x"
NORMAL = ["dp3 r8.w, cb3[7].xyzx, cb3[7].xyzx", "rsq r8.w, r8.w", "mul r8.xyz, r8.wwww, cb3[7].xyzx"]


def canopy(gain=2.25):
    grid = (1, 9, 3, 11, 13, 5, 15, 7, 4, 12, 2, 10, 16, 8, 14, 6)
    lit = f"l({gain}, {gain}, {gain}, 0)"
    return [f"mov x2[{i}].x, l({n/17:.6f})" for i, n in enumerate(grid)] + [
        "ishl r1.x, r1.x, l(2)", "and r1.xy, r1.xyxx, l(12, 3, 0, 0)", "iadd r1.w, r1.y, r1.x",
        "mov r1.w, x2[r1.w + 0].x", "add r1.w, -r1.w, l(1.0)", SAMPLE,
        "mad r1.w, r7.w, cb4[11].w, -r1.w", "lt r1.w, r1.w, l(0.0)", "discard_nz r1.w",
        *NORMAL, "mul r8.xyz, r7.xyzx, r8.xyzx", f"mul r3.xyz, cb3[7].xyzx, {lit}",
        "mul r7.xyz, r7.xyzx, r3.xyzx", f"mad r8.xyz, r8.xyzx, {lit}, -r7.xyzx",
        "mad o0.xyz, cb4[8].xxxx, r8.xyzx, r7.xyzx", "ret"]


def tinted(cutoff=.37):
    return [SAMPLE, f"add r7.w, r7.w, l(-{cutoff})", "mul r7.xyz, v5.xyzx, r7.xyzx",
            "lt r7.w, r7.w, l(0.0)", "discard_nz r7.w", *NORMAL,
            "mad r8.xyz, r7.xyzx, r8.xyzx, -r7.xyzx",
            "mad r7.xyz, cb4[9].zzzz, r8.xyzx, r7.xyzx",
            "sample_b r8.xyzw, v1.xyxx, t3.xyzw, s3, cb3[0].x",
            "mad o0.xyz, r7.xyzx, cb4[13].xyzx, r8.xyzx", "ret"]


class EnvironmentProgramTests(unittest.TestCase):
    def test_normalized_light_blend_and_gain_are_reflected(self):
        from unity_environment_program import response
        for gain in (.75, 2.25):
            self.assertEqual(response(canopy(gain), TEX, NAMES, VERTEX),
                             {"normalizeLight": "_SunlightScaler", "baseIntensity": gain, "ditherFade": "_Fade"})

    def test_vertex_tint_alpha_clip_and_emission_follow_bound_resources(self):
        from unity_environment_program import response
        self.assertEqual(response(tinted(), TEX, NAMES, VERTEX),
                         {"lightMix": "_SunColorMultiply", "vertexColor": True, "baseColor": "_Color",
                          "emission": "_Emission", "cutoff": .37})

    def test_unrelated_or_incomplete_program_is_not_guessed(self):
        from unity_environment_program import response
        for lines in (canopy()[1:], tinted()[:-2], canopy(-1), canopy(18),
                      [x.replace("cb4[8].xxxx", "cb4[8].yyyy") for x in canopy()],
                      [x.replace("2.25, 2.25, 2.25", "2.25, 2.25, 0.5") for x in canopy()],
                      [x.replace("cb3[7].xyzx", "cb3[7].zxyx") for x in tinted()],
                      [x for x in tinted() if "discard" not in x]):
            with self.subTest(lines=lines[-3:]):
                self.assertIsNone(response(lines, TEX, NAMES, VERTEX))
        for names in ({}, {"t9": "_Unused"}, {"t9": "_MainTex", "t3": "_Normal"}):
            self.assertIsNone(response(tinted(), names, NAMES, VERTEX))

    def test_vertex_color_is_verified_against_the_source_stage(self):
        from unity_environment_program import response
        self.assertIsNone(response(tinted(), TEX, NAMES, VERTEX[:-1]))
        self.assertIsNone(response(tinted(), TEX, NAMES, [s.replace("COLOR", "NORMAL") for s in VERTEX]))
        self.assertIsNone(response(canopy(), TEX, NAMES, []))

    def test_invalid_grid_coordinates_or_mutated_rgb_are_not_equivalent(self):
        from unity_environment_program import response
        tests = (("l(12, 3,", "l(12, 7,"), ("iadd r1.w", "iadd r1.z"),
                 ("x2[r1.w", "x2[r7.w"), ("r1.x, l(2)", "r1.x, l(1)"))
        for before, after in tests:
            with self.subTest(before=before):
                self.assertIsNone(response([s.replace(before, after) for s in canopy()], TEX, NAMES, VERTEX))
        self.assertIsNone(response(tinted()[:-1] + ["mov o0.x, v1.x", "ret"], TEX, NAMES, VERTEX))
        self.assertIsNone(response(tinted(), TEX, NAMES, VERTEX + ["mul o1.xy, v1.xyxx, v1.xyxx"]))
        self.assertIsNone(response(tinted() + ["discard_nz r7.x"], TEX, NAMES, VERTEX))

    def test_scalar_packing_does_not_consume_neighbouring_lanes(self):
        from unity_shader_program import bindings
        names = [("B", 1), ("_Color", 2), ("_SunlightScaler", 3), ("_Fade", 4)]
        table = {"m_TextureParams": [], "m_ConstantBufferBindings": [{"m_NameIndex": 1, "m_Index": 4}],
                 "m_ConstantBuffers": [{"m_NameIndex": 1, "m_VectorParams": [
                     {"m_Index": offset, "m_NameIndex": name, "m_Dim": size}
                     for name, offset, size in [(2, 208, 4), (3, 128, 1), (4, 188, 1)]]}]}
        self.assertEqual(bindings(names, table, packed=True)[1],
                         {"cb4[13]": "_Color", "cb4[8].x": "_SunlightScaler", "cb4[11].w": "_Fade"})


class EnvironmentMaterialTests(unittest.TestCase):
    def setUp(self):
        from PIL import Image
        from unity_source import Project
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        assets = root / "Assets"
        assets.mkdir()
        self.ref = {"guid": "b" * 32, "fileID": "4800000"}
        self.mat = SimpleNamespace(source_id="123", kind="Material", path=assets / "Garden.mat", data={})
        self.shader = assets / "Sample.shader"
        self.shader.write_text('Shader "Shader Graphs/Canopy A" { Properties {} }', encoding="utf8")
        self.shader.with_suffix(".shader.meta").write_text("guid: " + self.ref["guid"])
        self.bundle = assets / "example.bundle"
        self.bundle.write_bytes(b"UnityFS\0example")
        self.slot = {"m_Texture": {"guid": "d" * 32, "fileID": "2800000"}, "m_Scale": {"x": 1, "y": 1}}
        (assets / "input.png.meta").write_text("guid: " + self.slot["m_Texture"]["guid"])
        Image.new("RGBA", (2, 2), (45, 70, 90, 130)).save(assets / "input.png")
        self.project = Project(root)
        self.project.preserve_unity_properties = True
        self.project.runtime_config = {"sourceLighting": {"shaderBundle": "Assets/example.bundle"}}
        mock = patch("unity_environment_program.inspect_program")
        self.reflect = mock.start()
        self.addCleanup(mock.stop)

    def build(self, lines, values, *, textures=None):
        from unity_environment_program import response
        from unity_material import compile_material
        from unity_mesh import Model
        self.reflect.return_value = {"parameters": response(lines, TEX, NAMES, VERTEX), "variants": [15]}
        model, report = Model(), []
        props = {"m_Floats": [{k: v} for k, v in values.items()],
                 "m_Colors": [{"_BaseColor": dict(r=.1, g=.8, b=.4, a=0)}, {"_Color": dict(r=.8, g=.3, b=.6, a=.1)}],
                 "m_TexEnvs": [{k: v} for k, v in (textures or {}).items()]}
        self.mat.data = {"m_Name": "Sample", "m_Shader": self.ref, "m_SavedProperties": props}
        compile_material(self.project, model, self.mat, report)
        return model.data["materials"][0], report[0]

    def test_no_project_or_material_name_matching_and_one_read_per_program(self):
        for i, v in enumerate((.7, .1)):
            material, info = self.build(canopy(), {"_SunlightScaler": v, "_Fade": i, "_Surface": 1, "_AlphaClip": 0})
            self.assertEqual(material["alphaMode"], "MASK")
            hdr = material["extras"]["azureRenderMaterial"]
            self.assertEqual(hdr["class"], "environment")
            self.assertEqual(hdr["environmentUnlit"],
                             {"schemaVersion": 1, "normalizeLight": v, "ditherFade": i, "baseIntensity": 2.25})
            self.assertEqual(material["pbrMetallicRoughness"]["baseColorFactor"], [1, 1, 1, 1])
            self.assertEqual(info["profile"]["program"]["variants"], [15])
            self.assertEqual(info["profile"]["program"]["shader"], "Shader Graphs/Canopy A")
        self.reflect.assert_called_once()
        self.assertIn("Assets/example.bundle", self.project.dependencies)

    def test_environment_tint_is_vector_rgb_and_clip_comes_from_program(self):
        material, info = self.build(tinted(.44), {"_SunColorMultiply": .2, "_Cutoff": .9, "_AlphaClip": 0},
                                    textures={"_Emission": {"m_Texture": {"fileID": 0}}})
        self.assertEqual(material["pbrMetallicRoughness"]["baseColorFactor"], [.8, .3, .6, 1])
        self.assertEqual(material["alphaMode"], "MASK")
        self.assertEqual(material["alphaCutoff"], .44)
        self.assertNotIn("emissiveTexture", material)
        self.assertNotIn("emissiveFactor", material)
        self.assertEqual(material["extras"]["azureRenderMaterial"]["environmentUnlit"],
                         {"schemaVersion": 1, "lightMix": .2, "vertexColor": True})
        self.assertEqual(info["profile"]["class"], "environment")
        self.assertNotIn("_Cutoff", {k for k, value in info["mapped"].items() if value == "alphaCutoff"})

    def test_empty_response_or_absent_bundle_keeps_regular_materials(self):
        unmatched, _ = self.build([], {"_SunColorMultiply": .4})
        self.assertEqual(unmatched["extras"]["azureRenderMaterial"]["class"], "generic")
        self.project.runtime_config = {}
        regular, _ = self.build(tinted(), {"_SunColorMultiply": .4})
        self.assertEqual(regular["extras"]["azureRenderMaterial"]["class"], "generic")
        self.assertEqual(regular["pbrMetallicRoughness"]["baseColorFactor"], [.1, .8, .4, 0])
        self.reflect.assert_called_once()

    def test_invalid_controls_abort_before_publication(self):
        for val in ("nan", 1.1, -1):
            with self.assertRaisesRegex(ValueError, "_Fade"):
                self.build(canopy(), {"_SunlightScaler": .75, "_Fade": val})

    def test_bound_emission_uses_its_sampler_without_old_pbr_factors(self):
        material, info = self.build(tinted(), {"_SunColorMultiply": .5}, textures={
            "_MainTex": self.slot, "_Emission": self.slot, "_BaseMap": {"m_Texture": {"fileID": 0}}})
        self.assertIn("baseColorTexture", material["pbrMetallicRoughness"])
        self.assertIn("emissiveTexture", material)
        self.assertEqual(material["emissiveFactor"], [1, 1, 1])
        self.assertEqual(info["mapped"]["_Emission"], "emissiveTexture")
        self.assertEqual(info["mapped"]["_MainTex"], "baseColorTexture")

    def test_non_candidate_does_not_read_the_shader_bundle(self):
        self.build(tinted(), {"_Glossiness": .4})
        self.reflect.assert_not_called()

    def test_project_bundle_must_be_local_and_change_invalidates_published_inputs(self):
        from unity_surface_refresh import _current
        compiler = SimpleNamespace(project=self.project)
        inputs = {"producer": "1", "inputs": {}, "published": [], "shaderBundle": "Assets/example.bundle"}
        self.assertTrue(_current(compiler, {"sourceMaterials": inputs}, "1"))
        for path in ("../unsafe.bundle", str(self.bundle), "Assets/Sample.shader"):
            self.project.runtime_config = {"sourceLighting": {"shaderBundle": path}}
            self.assertFalse(_current(compiler, {"sourceMaterials": inputs}, "1"))
            with self.assertRaises(ValueError):
                self.build(tinted(), {"_SunColorMultiply": 1})
        self.project.runtime_config = {}
        self.assertFalse(_current(compiler, {"sourceMaterials": inputs}, "1"))
        self.reflect.assert_not_called()

    def test_assigned_slots_keep_direct_uvs_and_provenance(self):
        slot = dict(self.slot, m_Scale={"x": 5, "y": .3}, m_Offset={"x": .4, "y": .6})
        mat, audit = self.build(tinted(), {"_SunColorMultiply": .7, "_AlphaClip": 0}, textures={"_MainTex": slot})
        self.assertEqual(audit["scaleOffset"], {"baseColorTexture": [1, 1, 0, 0]})
        self.assertNotIn("unityUVBake", mat["extras"])
        self.assertIn("_BaseColor", mat["extras"]["unityImportProperties"])
        self.assertEqual(audit["profile"]["program"]["source"], "Assets/example.bundle")
        self.assertEqual(audit["mappedCount"], audit["properties"])
