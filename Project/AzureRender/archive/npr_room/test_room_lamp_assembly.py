import json
from pathlib import Path
from struct import pack
import tempfile
import unittest

from tools.build_face_sdf import encode_png, write_glb
from tools.npr_room.captured_accessories import captured_material
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_lamp_assembly import fixtures
from tools.npr_room.test_original_room_registration import pose


class RoomLampAssemblyTest(unittest.TestCase):
    def test_source_first_emission_with_transparent_depth(self):
        source = {"shader": "Hidden/lilToonTransparent", "renderQueue": 2000,
                  "floats": [{"name": name, "value": value} for name, value in
                             {"_ZTest": 4, "_ZWrite": 1, "_SrcBlend": 1, "_DstBlend": 10, "_UseEmission": 1}.items()],
                  "colors": [{"name": "_EmissionColor", "value": dict(r=1.5, g=1, b=.125, a=1)}],
                  "textures": []}
        document = {}
        material = captured_material(document, source, {}, None, "source", allow_transparent=True)
        self.assertEqual(material["alphaMode"], "BLEND")
        self.assertEqual(material["extras"]["azureRenderMaterial"]["blendDepth"],
                         {"schemaVersion": 1, "write": True, "compare": "less-or-equal"})
        self.assertEqual(material["emissiveFactor"], [1, 2/3, 1/12])
        self.assertEqual(material["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"], 1.5)
        self.assertEqual(document["extensionsUsed"], ["KHR_materials_emissive_strength"])
        with self.assertRaises(ValueError):
            captured_material({}, source, {}, None, "opaque caller")
        next(row for row in source["floats"] if row["name"] == "_SrcBlend")["value"] = 2
        with self.assertRaises(ValueError):
            captured_material({}, source, {}, None, "different blend", allow_transparent=True)

    def test_mounts_missing_source_parent_and_gates_fixture_without_overwriting_legacy(self):
        with tempfile.TemporaryDirectory() as directory:
            room = Path(directory)
            assets = room / "assets"
            assets.mkdir()
            script = assets / "phase.lua"
            script.write_text("local function selectSky(index) end\n", encoding="utf-8")
            model = assets / "mesh.glb"
            write_glb(model, {"asset": {"version": "2.0"}, "buffers": [{"byteLength": 36}],
                "bufferViews": [{"buffer": 0, "byteLength": 36}],
                "accessors": [{"bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3"}],
                "materials": [{"name": "unity-slot-0"}], "nodes": [{"name": "Light", "mesh": 0}],
                "meshes": [{"primitives": [{"attributes": {"POSITION": 0}, "material": 0}]}],
                "scenes": [{"nodes": [0]}]}, pack("<9f", 0, 0, 0, 1, 0, 0, 0, 1, 0))
            image = room / "light.png"
            image.write_bytes(encode_png(1, 1, bytes((242, 182, 48, 255))))
            catalog = room / "images.json"
            catalog.write_text(json.dumps({"slots": {"a" * 32: {"source": "light.png", "media": image.name,
                "sha256": digest(image), "srgb": True}}}), encoding="utf-8")
            fixture_path = "Weather/Evening/Light"
            binding = {"texture": "light", "scale": {"x": 1, "y": 1}, "offset": {"x": 0, "y": 0}}
            frame = {"transforms": [pose("Weather", 1, 0), pose("Weather/Evening", 2, 1), pose(fixture_path, 3, 2)],
                "renderers": [{"path": fixture_path, "transformId": 3, "kind": "MeshRenderer", "mesh": "Light",
                    "enabled": True, "visible": True, "materials": [{"slot": 0, "name": "warm light", "shader": "lilToon",
                        "renderQueue": 2000, "floats": [{"name": "_UseEmission", "value": 1}],
                        "colors": [{"name": "_EmissionColor", "value": dict(r=1, g=.5, b=.25, a=1)}],
                        "textures": [binding | {"name": name} for name in ("_MainTex", "_EmissionMap")]}]}]}
            renderable = {"type": "azure.renderable", "version": 1, "data": {"visible": True}}
            legacy = {"id": "old", "name": "Old", "parentId": "weather", "components": {"azure.renderable": renderable}}
            level = {"nodes": [{"id": "weather", "name": "Weather", "components": {}}, legacy], "resources": []}
            spec = {"phase": "Evening", "script": script.name, "fixtures": [{"path": fixture_path, "legacy": "old",
                "legacyPhases": ["Morning"], "mesh": model.name, "meshSHA256": digest(model)}]}
            result = fixtures(room, level, frame, catalog, spec)
            anchor, lamp = level["nodes"][-2:]
            self.assertEqual((anchor["parentId"], lamp["parentId"]), ("weather", anchor["id"]))
            self.assertEqual(lamp["components"]["azure.transform"]["data"]["translation"], [1, 2, -3])
            self.assertTrue(legacy["components"]["azure.renderable"]["data"]["visible"])
            self.assertFalse(lamp["components"]["azure.renderable"]["data"]["visible"])
            self.assertEqual(result["gates"], {lamp["id"]: ["Evening"], "old": ["Morning"]})
            source = result["fixtures"][0]
            self.assertEqual(source["slots"][0]["textures"], {"base": digest(image), "emission": digest(image)})
            self.assertEqual(len(list((assets / "source-fixtures").glob("*.png"))), 1)
            self.assertIn(lamp["id"], script.read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
