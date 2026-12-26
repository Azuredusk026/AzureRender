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

    def compiler(self, textures=None, floats=None, **keywords):
        path = self.assets / "surface.mat"
        data = {"m_Name": "Test surface", "m_SavedProperties": {
            "m_TexEnvs": [{k: v} for k, v in (textures or {}).items()],
            "m_Floats": [{k: v} for k, v in (floats or {}).items()]}, **keywords}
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
