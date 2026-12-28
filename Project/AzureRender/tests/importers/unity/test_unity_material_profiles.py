"""Synthetic color swatches for identity-based Unity material imports."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

from PIL import Image
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_material import material_slot
from unity_material_profiles import load_profiles
from unity_mesh import Model
from unity_source import Project


SHADER = {"guid": "b"*32, "fileID": 4800000}
MATERIAL = {"guid": "a"*32, "fileID": 2100000}
HAIR = {"power": 320, "strength": 1.2, "strandShift": -.15, "rampRow": 4,
        "upperLimit": 1.5, "cameraOffset": [0, .1, 0]}
RIM = {"color": [1, .8, .6], "intensity": .4, "width": .25}


class UnityMaterialProfileTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory(prefix="A1A2-profiles-")
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.path = self.root / "profiles.json"

    def load(self, *rules):
        self.path.write_text(json.dumps({"schemaVersion": 1, "rules": rules}), encoding="utf-8")
        return load_profiles(self.path)

    def swatch(self, digit, height=1):
        path = self.assets / f"{digit}.png"
        Image.new("RGB", (2, height), (digit, 64, 128)).save(path)
        guid = str(digit)*32
        path.with_suffix(".png.meta").write_text("guid: " + guid)
        return {"m_Texture": {"guid": guid, "fileID": 2800000}}

    def compiler(self, *materials):
        path = self.assets / "card.mat"
        path.with_suffix(".mat.meta").write_text("guid: " + MATERIAL["guid"])
        path.write_text("".join(f"--- !u!21 &{2100000 + i}\n" + yaml.safe_dump(
            {"Material": {"m_Name": "Card", "m_Shader": SHADER, **data}})
            for i, data in enumerate(materials)), encoding="utf-8")
        return SimpleNamespace(project=Project(self.root), output=self.root, materials=[])

    def test_npr_details_survive_material_and_gltf_export(self):
        ring = dict(strength=.5, width=.14, elevation=-.1, anisotropy=.6, color=[1.4, 1, .8])
        soft = dict(strength=.7, width=.29, threshold=.34, occlusion=1, color=[.65, .6, .58])
        for category, field, data in (("hair", "angelRing", ring), ("skin", "softShadow", soft),
                                      ("face", "softShadow", soft), ("fabric", "softShadow", soft)):
            with self.subTest(category=category):
                compiler = self.compiler({"m_SavedProperties": {}})
                rule = {"shader": SHADER, "class": category, field: data}
                compiler.project.material_profiles = self.load(rule)
                model = Model()
                _, (_, identity) = material_slot(compiler, model, MATERIAL, 0)
                native = json.loads((self.root / f"material-{identity}.azurematerial").read_text(encoding="utf-8"))
                profile = native["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
                self.assertEqual(profile[field], {"schemaVersion": 1, **data})
                self.assertEqual(model.data["materials"][0]["extras"]["azureRenderMaterial"], profile)
                for invalid in ({**data, "width": 0}, {**data, "color": [1, 1]}, {**data, "strength": True},
                                {**data, "other": 0}, {**data, "strength": 5 if category == "hair" else 1.1}):
                    with self.assertRaises(ValueError):
                        self.load({**rule, field: invalid})
                with self.assertRaises(ValueError):
                    self.load({**rule, "class": "metal"})

    def test_hair_and_aliases_survive_native_export_and_model_remapping(self):
        aliases = {"_Tint": "_BaseColor", "_Albedo": "_BaseMap", "_Detail": "_BumpMap",
                   "_Depth": "_BumpScale", "_Steps": "_Ramp", "_Clip": "_AlphaClip", "_Edge": "_Cutoff"}
        rule = {"shader": dict(SHADER, guid="B"*32), "class": "hair", "aliases": aliases,
                "styleParameters": [1, 1, .4, .8], "hair": HAIR, "radianceScale": 1.15}
        saved = {"m_TexEnvs": [{"_Albedo": self.swatch(1)}, {"_Detail": self.swatch(2)}, {"_Steps": self.swatch(3)}],
                 "m_Floats": [{"_Depth": .75}, {"_Edge": .35}], "m_Ints": [{"_Clip": 1}],
                 "m_Colors": [{"_Tint": {"r": .2, "g": .3, "b": .5, "a": 1}}]}
        compiler = self.compiler({"m_SavedProperties": saved, "m_ValidKeywords": ["_NORMALMAP"]})
        compiler.project.material_profiles = self.load(rule)
        model = Model()
        _, (_, identity) = material_slot(compiler, model, MATERIAL, 0)
        native = json.loads((self.root / f"material-{identity}.azurematerial").read_text(encoding="utf-8"))
        self.assertEqual((native["schemaVersion"], native["typeId"], len(native["textures"])), (3, "azure.profile", 3))
        surface = native["surface"]["materials"][0]
        self.assertEqual(surface["pbrMetallicRoughness"]["baseColorFactor"], [.2, .3, .5, 1])
        self.assertEqual(surface["normalTexture"], {"index": 1, "scale": .75})
        self.assertEqual((surface["alphaMode"], surface["alphaCutoff"]), ("MASK", .35))
        profile = surface["extras"]["azureRenderMaterial"]
        self.assertEqual(profile, {"schemaVersion": 2, "class": "hair", "hair": HAIR,
                                   "styleParameters": rule["styleParameters"], "radianceScale": 1.15,
                                   "features": ["stylized-shadow", "hair-anisotropy", "diffuse-ramp"],
                                   "diffuseRamp": {"schemaVersion": 1, "texture": 2}})
        self.assertEqual(model.data["materials"][0]["extras"]["azureRenderMaterial"], profile)
        other = Model()
        other.data.update(images=[{"uri": "existing.png"}], textures=[{"source": 0}])
        material_slot(compiler, other, MATERIAL, 1)
        remapped = other.data["materials"][0]
        self.assertEqual(remapped["normalTexture"]["index"], 2)
        self.assertEqual(remapped["extras"]["azureRenderMaterial"]["diffuseRamp"]["texture"], 3)
        row, = compiler.materials
        self.assertEqual(set(row["mapped"]), set(aliases))
        self.assertEqual(row["profile"]["matchedBy"], "shader")
        self.assertEqual(compiler.project.warnings, [])

    def test_material_rule_replaces_shader_rule_and_never_leaks_bindings(self):
        profiles = self.load({"shader": SHADER, "class": "fabric", "aliases": {"_Glass": "_Surface"}},
                             {"material": dict(MATERIAL, fileID="2100000"), "class": "skin", "rim": RIM})
        compiler = self.compiler({}, {"m_SavedProperties": {"m_Floats": [{"_Glass": 1}],
                                                             "m_TexEnvs": [{"_Ramp": self.swatch(4)}]}},
                                 {"m_SavedProperties": {"m_Floats": [{"_Glass": 0}]}})
        compiler.project.material_profiles = profiles
        model = Model()
        for i in range(3):
            material_slot(compiler, model, dict(MATERIAL, fileID=2100000+i), i)
        skin, first, second = model.data["materials"]
        self.assertEqual(skin["extras"]["azureRenderMaterial"]["colorAdjustment"], {"schemaVersion": 1, "rim": RIM})
        self.assertEqual([row["profile"]["class"] for row in compiler.materials], ["skin", "fabric", "fabric"])
        self.assertEqual((first["alphaMode"], second["alphaMode"]), ("BLEND", "OPAQUE"))
        self.assertEqual(second["extras"]["azureRenderMaterial"]["features"], ["stylized-shadow"])
        self.assertNotIn("diffuseRamp", second["extras"]["azureRenderMaterial"])
        self.assertEqual(compiler.project.warnings, [])

    def test_emission_scale_uses_texture_and_respects_disabled_materials(self):
        saved = {"m_TexEnvs": [{"_EmissionMap": self.swatch(3)}],
                 "m_Colors": [{"_EmissionColor": {"r": 1.5, "g": .75, "b": .25, "a": 1}}]}
        compiler = self.compiler({"m_SavedProperties": saved},
                                 {"m_SavedProperties": dict(saved, m_Floats=[{"_UseEmission": 0}])})
        compiler.project.material_profiles = self.load({"shader": SHADER, "class": "generic", "emissionScale": 2})
        model = Model()
        for i in range(2):
            material_slot(compiler, model, dict(MATERIAL, fileID=2100000+i), i)
        lit, dark = model.data["materials"]
        self.assertEqual(lit["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"], 3)
        self.assertEqual(lit["emissiveFactor"], [1, .5, 1/6])
        self.assertIn("emissiveTexture", lit)
        self.assertNotIn("emissionScale", lit["extras"]["azureRenderMaterial"])
        self.assertEqual(compiler.materials[0]["profile"]["emissionScale"], 2)
        self.assertNotIn("emissiveFactor", dark)
        self.assertNotIn("emissiveTexture", dark)

    def test_base_tint_preserves_coverage_and_source_color(self):
        saved = {"m_Colors": [{"_Color": {"r": .8, "g": .5, "b": .75, "a": .5}}]}
        compiler = self.compiler({"m_SavedProperties": saved}, {"m_SavedProperties": saved})
        compiler.project.material_profiles = self.load({"material": MATERIAL, "class": "hair",
                                                        "baseColorTint": [.5, .25, 1]})
        model = Model()
        for i in range(2):
            material_slot(compiler, model, dict(MATERIAL, fileID=2100000+i), i)
        tinted, original = model.data["materials"]
        self.assertEqual(tinted["pbrMetallicRoughness"]["baseColorFactor"], [.4, .125, .75, .5])
        self.assertEqual(original["pbrMetallicRoughness"]["baseColorFactor"], [.8, .5, .75, .5])

    def test_missing_none_and_unmatched_profiles_keep_legacy_output_and_warnings(self):
        results = []
        for profiles in (None, self.load({"shader": dict(SHADER, fileID=4800001), "class": "hair"},
                                         {"material": dict(MATERIAL, guid="c"*32), "class": "skin"}), "absent"):
            compiler = self.compiler({})
            if profiles != "absent":
                compiler.project.material_profiles = profiles
            model = Model()
            material_slot(compiler, model, MATERIAL, 0)
            results.append((model.data, compiler.materials, compiler.project.warnings))
        self.assertEqual(results[0], results[1])
        self.assertEqual(results[1], results[2])
        self.assertEqual(results[0][2][0]["field"], "m_Shader")

    def test_diagnostics_retain_original_fields_and_keywords(self):
        compiler = self.compiler({"m_SavedProperties": {"m_TexEnvs": [{"_Steps": self.swatch(5, 2)}],
                                                         "m_Floats": [{"_Unknown": 1}]},
                                  "m_ValidKeywords": ["_NEW"], "m_InvalidKeywords": ["_OLD"]})
        compiler.project.material_profiles = self.load({"shader": SHADER, "class": "skin",
                                                       "aliases": {"_Steps": "_Ramp", "_Tint": "_BaseColor"}})
        material_slot(compiler, Model(), MATERIAL, 0)
        row, = compiler.materials
        self.assertEqual(set(row["unsupported"]), {"_Steps", "_Tint", "_Unknown", "keyword._NEW"})
        self.assertCountEqual([w["field"] for w in compiler.project.warnings], row["unsupported"])
        self.assertEqual(row["invalidKeywords"], ["_OLD"])

    def test_rejects_ambiguous_or_unsafe_manifests(self):
        rule = {"shader": SHADER, "class": "hair"}
        for change in ({"material": MATERIAL}, {"shader": dict(SHADER, fileID=0)}, {"shader": dict(SHADER, guid="../x")},
                       {"class": "guess"}, {"aliases": {"_X": "_Unknown"}}, {"aliases": {"../x": "_Ramp"}},
                       {"aliases": {"_X": "_Ramp", "_Y": "_Ramp"}}, {"aliases": {"_X": "eval(1)"}},
                       {"features": ["hair-ramp"]}, {"diffuseRamp": {"texture": 1}}, {"hair": dict(HAIR, dataTexture=0)},
                       {"class": "skin", "hair": HAIR}, {"hair": dict(HAIR, strength=True)},
                       {"hair": dict(HAIR, power=2049)}, {"hair": dict(HAIR, strandShift=float("nan"))},
                       {"hair": dict(HAIR, rampRow=2.5)}, {"hair": dict(HAIR, upperLimit=0)},
                       {"hair": dict(HAIR, upperLimit=1e-50)}, {"styleParameters": [1, 1, 1, -1]},
                       {"radianceScale": 16.1}, {"radianceScale": -0.01},
                       {"emissionScale": 16.1}, {"emissionScale": -1}, {"emissionScale": True},
                       {"baseColorTint": [1, 1, 1, 1]}, {"baseColorTint": [1, 1.1, 1]},
                       {"radianceScale": float("nan")}, {"radianceScale": True},
                       {"rim": RIM}, {"class": "skin", "rim": dict(RIM, width=1 - 1e-9)}):
            with self.subTest(change=change), self.assertRaises(ValueError):
                self.load({**rule, **change})
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            self.load(rule, dict(rule, shader={"guid": "B"*32, "fileID": "4800000"}))
        for raw in ('{"schemaVersion":1,"rules":[{"class":"skin","class":"hair"}]}',
                    '{"schemaVersion":true,"rules":[]}', '{"schemaVersion":2,"rules":[]}'):
            self.path.write_text(raw)
            with self.subTest(raw=raw), self.assertRaises(ValueError):
                load_profiles(self.path)

    def test_rejects_wrong_source_type_range_and_property_collisions(self):
        for values in ([{"_Steps": 1}], [{"_Edge": 1.5}], [{"_Edge": .2}, {"_Cutoff": .5}],
                       [{"_Edge": .2}, {"_AlphaCutoff": .5}], [{"_Edge": .2}, {"_Edge": .5}]):
            compiler = self.compiler({"m_SavedProperties": {"m_Floats": values}})
            compiler.project.material_profiles = self.load({"shader": SHADER, "class": "fabric",
                                                           "aliases": {"_Steps": "_Ramp", "_Edge": "_Cutoff"}})
            with self.subTest(values=values), self.assertRaises(ValueError):
                material_slot(compiler, Model(), MATERIAL, 0)
            self.assertEqual(compiler.materials, [])
        invalid = {"m_Texture": {"fileID": 2800000, "path": "../image.png"}}
        compiler = self.compiler({"m_SavedProperties": {"m_TexEnvs": [{"_Steps": invalid}]}})
        compiler.project.material_profiles = self.load({"shader": SHADER, "class": "skin", "aliases": {"_Steps": "_Ramp"}})
        with self.assertRaisesRegex(ValueError, "_Steps.*path"):
            material_slot(compiler, Model(), MATERIAL, 0)


if __name__ == "__main__":
    unittest.main()
