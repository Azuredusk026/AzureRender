"""Refresh changed rendering rules without replacing meshes or their texture slots."""
from pathlib import Path
import json
import sys
from tempfile import TemporaryDirectory
from types import SimpleNamespace
import unittest

from PIL import Image
import yaml

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_material import material_slot
from unity_material_profiles import load_profiles
from unity_mesh import Model
from unity_source import Project

REF = {"guid": "a"*32, "fileID": "2100000"}
SHADER = {"guid": "b"*32, "fileID": "4800000"}
TEX = {"guid": "c"*32, "fileID": "2800000"}


class RefreshRules(unittest.TestCase):
    def setUp(self):
        area = TemporaryDirectory()
        self.addCleanup(area.cleanup)
        self.root = Path(area.name)
        sources = self.root / "Assets"
        sources.mkdir()
        self.image = sources / "card.png"
        Image.new("RGB", (3, 3), "#638dc3").save(self.image)
        self.image.with_suffix(".png.meta").write_text("guid: " + TEX["guid"])
        path = sources / "card.mat"
        path.with_suffix(".mat.meta").write_text("guid: " + REF["guid"])
        tint = {"r": .8, "g": .6, "b": .5, "a": .3}
        saved = {"m_TexEnvs": [{"_BaseMap": {"m_Texture": TEX}}],
                 "m_Colors": [{"_BaseColor": tint}]}
        path.write_text("".join(f"--- !u!21 &{2100000 + i}\n" + yaml.safe_dump(
            {"Material": {"m_Name": "Card", "m_Shader": SHADER, "m_SavedProperties": saved}})
            for i in range(2)), encoding="utf-8")
        owner = SimpleNamespace(project=Project(self.root), output=self.root, materials=[])
        owner.project.preserve_unity_properties = True
        self.rows = owner.materials
        for i in range(2):
            material_slot(owner, Model(), dict(REF, fileID=str(2100000 + i)), i, environment=True)
        self.files = [self.root / row["asset"].removeprefix("assets:/") for row in self.rows]
        self.rules = [{"material": REF, "class": "generic", "baseColorTint": [.5, .75, 1]}]

    def refresh(self):
        from unity_bound_materials import refresh_materials
        path = self.root / "profiles.json"
        path.write_text(json.dumps({"schemaVersion": 1, "rules": self.rules}), encoding="utf-8")
        return refresh_materials(Project(self.root), self.root, self.rows, load_profiles(path))

    def test_tint_is_recompiled_from_source_without_accumulation(self):
        other = self.files[1].read_bytes()
        self.assertEqual(self.refresh(), 1)
        first = self.files[0].read_bytes()
        self.assertEqual(self.refresh(), 1)
        self.assertEqual(self.files[0].read_bytes(), first)
        self.assertEqual(self.files[1].read_bytes(), other)
        result = json.loads(first)["surface"]["materials"][0]
        factors = result["pbrMetallicRoughness"]["baseColorFactor"]
        for actual, expected in zip(factors, [.4, .45, .5, .3], strict=True):
            self.assertAlmostEqual(actual, expected)
        self.assertTrue(result["doubleSided"])
        self.assertEqual(self.rows[0]["profile"]["matchedBy"], "material")
        self.rules = []
        self.assertEqual(self.refresh(), 1)
        self.assertEqual(json.loads(self.files[0].read_bytes())["surface"]["materials"][0]
                         ["pbrMetallicRoughness"]["baseColorFactor"], [.8, .6, .5, .3])

    def test_shader_matches_and_validates_all_targets_before_writing(self):
        self.rules = [{"shader": SHADER, "class": "generic", "radianceScale": .87}]
        first = self.files[0].read_bytes()
        self.files[1].with_suffix(".azurematerial.azmeta").write_text('{"id":"wrong"}')
        with self.assertRaisesRegex(ValueError, "identity"):
            self.refresh()
        self.assertEqual(self.files[0].read_bytes(), first)
        self.assertEqual(self.rows[0]["profile"]["matchedBy"], "fallback")

    def test_changed_image_cannot_reuse_a_texture_binding(self):
        first = self.files[0].read_bytes()
        Image.new("RGB", (3, 3), "#fff").save(self.image)
        with self.assertRaisesRegex(ValueError, "texture"):
            self.refresh()
        self.assertEqual(self.files[0].read_bytes(), first)

    def test_misdirected_asset_and_changed_uv_need_a_full_export(self):
        first = self.files[0].read_bytes()
        self.rows[0]["scaleOffset"]["baseColorTexture"] = [2, 2, 0, 0]
        with self.assertRaisesRegex(ValueError, "UV"):
            self.refresh()
        self.rows[0]["asset"] = "assets:/../card"
        with self.assertRaisesRegex(ValueError, "identity"):
            self.refresh()
        self.assertEqual(self.files[0].read_bytes(), first)
