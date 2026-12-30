"""Resolve the light loop used by a lilToon forward pass without altering the main-light response."""
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_liltoon import extract, material_source
from unity_source import Object, Project
from unity_stylized_toon import bind


class ToonLightingTests(unittest.TestCase):
    def setUp(self):
        area = tempfile.TemporaryDirectory(prefix="toon-pass-")
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.shader = self.assets / "Fibre.shader"
        self.shader.write_text('Shader "lilToon" { SubShader { UsePass "Hidden/MyPass/FORWARD" } }')
        self.shader.with_suffix(".shader.meta").write_text("guid: " + "a" * 32)
        self.forward = self.assets / "Hidden_MyPass.shader"
        self.forward.write_text('''Shader "Hidden/MyPass" {
            Pass { Name "FORWARD"
                HLSLPROGRAM
                #pragma multi_compile _ _ADDITIONAL_LIGHTS
                #include "Assets/lil_pipeline_urp.hlsl"
                #include "lil_common.hlsl"
                ENDHLSL
            }
        }''')
        (self.assets / "lil_pipeline_urp.hlsl").write_text("#define LIL_URP\n")
        (self.assets / "lil_common.hlsl").write_text('#include "lil_common_macro.hlsl"\n')
        self.lib = self.assets / "lil_common_macro.hlsl"
        self.body = '''void lilGetAdditionalLights(float3 p, inout float3 lightColor, inout float3 lightDirection)
        {
            Light lamp = GetAdditionalLight(i, p);
            // lamp.shadowAttenuation is deliberately absent from both expressions.
            lightColor += lamp.color.rgb * lamp.distanceAttenuation * strength;
            lightDirection += dot(lamp.color.rgb, w) * lamp.distanceAttenuation * strength * lamp.direction;
        }'''
        self.lib.write_text(self.body)

    def compile(self):
        self.project = Project(self.root)
        mat = Object("Material", {"m_Shader": {"fileID": 48, "guid": "a" * 32},
                                  "m_SavedProperties": {"m_Floats": [{"_UseShadow": 1}, {"_ShadowReceive": .75}]}},
                     self.assets / "Sample.mat", "21")
        source = extract(self.project, material_source(self.project, mat), None)
        extra = {"unityLilToon": source, "azureRenderMaterial": {}}
        bind({"extras": extra, "alphaMode": "OPAQUE", "pbrMetallicRoughness": {}}, {})
        return source, extra["azureRenderMaterial"]["stylizedToon"]

    def test_resolves_forward_library_and_separates_local_from_main(self):
        source, fields = self.compile()
        self.assertIs(fields["receiveLocalShadows"], False)
        self.assertEqual(fields["shadowReceive"], .75)
        self.assertEqual(source["additionalLights"]["source"], "Assets/lil_common_macro.hlsl")
        for name in ("Fibre.shader", "Hidden_MyPass.shader", "lil_common.hlsl", "lil_common_macro.hlsl",
                     "lil_pipeline_urp.hlsl"):
            self.assertIn("Assets/" + name, self.project.dependencies)

    def test_shadowed_branch_missing_urp_or_partial_loop_never_disables_shadows(self):
        for text in (self.body.replace("lamp.distanceAttenuation", "lamp.distanceAttenuation * lamp.shadowAttenuation"),
                     self.body.replace("GetAdditionalLight(i, p)", "GetAdditionalLight(i, p, mask)"),
                     self.body.replace("lightDirection +=", "unused +="), "/* " + self.body + " */"):
            with self.subTest(source=text):
                self.lib.write_text(text)
                self.assertTrue(self.compile()[1].get("receiveLocalShadows", True))
        self.lib.write_text(self.body)
        (self.assets / "lil_pipeline_urp.hlsl").write_text("// #define LIL_URP")
        self.assertTrue(self.compile()[1].get("receiveLocalShadows", True))

    def test_pass_declaration_and_entrypoint_must_match(self):
        src = self.forward.read_text()
        for stale in (src.replace("MyPass", "Unused"), src.replace("FORWARD", "OUTLINE")):
            self.forward.write_text(stale)
            self.assertNotIn("additionalLights", self.compile()[0])

    def test_unrelated_or_ambiguous_include_never_supplies_the_loop(self):
        (self.assets / "lil_common.hlsl").write_text('// #include "lil_common_macro.hlsl"')
        self.assertNotIn("additionalLights", self.compile()[0])
        (self.assets / "lil_common.hlsl").write_text('#include "lil_common_macro.hlsl"\n')
        self.lib.write_text(self.body + self.body.replace("GetAdditionalLight(i, p)", "GetAdditionalLight(i, p, m)"))
        self.assertNotIn("additionalLights", self.compile()[0])

    def test_shader_model_variants_must_agree(self):
        src = self.forward.read_text()
        variant = src[src.index("Pass {"):src.rindex("}")]
        self.forward.write_text(src[:-1] + variant + "}")
        self.assertFalse(self.compile()[1]["receiveLocalShadows"])
        self.forward.write_text(src[:-1] + variant.replace("lil_common.hlsl", "missing.hlsl") + "}")
        self.assertNotIn("additionalLights", self.compile()[0])
