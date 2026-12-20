import copy
import json
from pathlib import Path
import tempfile
import unittest

from .atrium_actor_profile import ASSET_ID, FIRST_LEVEL, apply_profile, build, highlight_texture


def surface(kind):
    cls = {"face": "face", "body": "skin", "hair": "hair", "fringe": "hair"}[kind]
    render = {"schemaVersion": 2, "displayTransform": "linear", "class": cls, "radianceScale": .25,
              "features": ["geometry-shadow"]}
    entry = dict(alphaMode="OPAQUE", extras=dict(azureRenderMaterial=render))
    if cls == "hair":
        entry["alphaMode"] = "MASK" if kind == "hair" else "BLEND"
        render["features"] += ["hair-projected-ramp", "hair-anisotropy", "diffuse-ramp"]
        render["hair"] = dict(projectedRamp=dict(lighting=dict(transparentHighlights=kind == "fringe")))
    else:
        render["nprDiffuse"] = dict(lightingInputs="host-scene-radiance")
        if kind == "face":
            render["features"].append("face-sdf-eligible")
            render["faceSdf"] = dict(schemaVersion=2, headNode="Bip001_Head")
    return dict(schemaVersion=3, typeId="azure.profile", textures={str(n): dict(asset=str(n)) for n in range(5)},
                surface=dict(materials=[entry], textures=[dict(source=n) for n in range(5)]))


def profile(doc):
    return doc["surface"]["materials"][0]["extras"]["azureRenderMaterial"]


class CharacterMaterialTests(unittest.TestCase):
    def test_face_preserves_original_bindings(self):
        source = surface("face")
        saved = copy.deepcopy(source)
        result = apply_profile(source, "face")
        self.assertEqual(source, saved)
        for index, value in source["textures"].items():
            self.assertEqual(result["textures"][index], value)
        self.assertEqual(result["textures"]["5"], dict(asset=ASSET_ID, usage="linear"))
        self.assertEqual(profile(result)["faceSdf"]["highlight"]["viewOffset"], [.03, 0])
        self.assertEqual(result["surface"]["textures"][-1], dict(source=5))
        self.assertTrue(profile(result)["nprDiffuse"]["mainBrightnessSaturation"])
        with self.assertRaises(ValueError):
            apply_profile(result, "face")

    def test_material_changes_are_independent(self):
        result = apply_profile(surface("face"), "face", highlight=False)
        self.assertNotIn("highlight", profile(result)["faceSdf"])
        result = apply_profile(surface("face"), "face", saturation=False)
        self.assertNotIn("mainBrightnessSaturation", profile(result)["nprDiffuse"])
        result = apply_profile(surface("body"), "body")
        self.assertEqual(len(result["textures"]), 5)
        for kind in ("hair", "fringe"):
            result = apply_profile(surface(kind), kind)
            light = profile(result)["hair"]["projectedRamp"]["lighting"]
            self.assertTrue(light["mainBrightnessSaturation"])
            self.assertEqual(light["transparentHighlights"], kind == "fringe")

    def test_rejects_unverified_slot_and_alpha_domain(self):
        for kind in ("face", "body", "hair", "fringe"):
            source = surface(kind)
            source["surface"]["materials"][0]["alphaMode"] = "UNKNOWN"
            with self.assertRaises(ValueError):
                apply_profile(source, kind)
        source = surface("face")
        source["surface"]["materials"][0]["emissiveTexture"] = dict(index=0)
        with self.assertRaises(ValueError):
            apply_profile(source, "face")
        with self.assertRaises(ValueError):
            build(Path("unused"), saturation=False)

    def test_missing_or_replaced_mip_is_not_regenerated(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            row = dict(sha256=FIRST_LEVEL, length=262144, name="20933-0.dat")
            scene = dict(frame=10401, event=804, size=[512, 512], format="BC7_UNORM", mips=[row]*10)
            data = dict(status="passed", textures={"20933": scene})
            (root/"20933-0.dat").write_bytes(bytes(262144))
            for count in (10, 9):
                scene["mips"] = [row]*count
                (root/"receipt.json").write_text(json.dumps(data))
                with self.assertRaises(ValueError):
                    highlight_texture(root)


if __name__ == "__main__":
    unittest.main()
