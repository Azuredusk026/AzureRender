"""Regression tests for the standalone atrium material overlay."""
import copy
import json
import struct
import unittest

from native_render.atrium_material_profile import PROFILE, cloth, glass, lighting, overlay


class AtriumMaterialTests(unittest.TestCase):
    def setUp(self):
        self.profile = json.loads(PROFILE.read_bytes())

    def test_refraction_preserves_binary_and_skips_unrelated_materials(self):
        params = {"texture": 4, "brightness": .271, "distortionStrength": .008}
        glass_material = {"name": "window", "extras": {
            "azureRenderMaterial": {"sceneRefraction": params}}}
        body = json.dumps({"materials": [glass_material, {"name": "opaque"}]}).encode()
        body += b" " * (-len(body) % 4)
        payload = struct.pack("<I4s4s", 4, b"BIN\0", b"mesh")
        raw = struct.pack("<4sIII4s", b"glTF", 2, 20 + len(body) + len(payload),
                          len(body), b"JSON") + body + payload
        fields = self.profile["glass"]
        self.assertIsNone(glass(raw, fields))
        result = glass(raw, dict(fields, material="window"))
        size, length = struct.unpack_from("<II", result, 8)
        self.assertEqual(size, len(result))
        self.assertEqual(length % 4, 0)
        self.assertEqual(result[20 + length:], payload)
        changed, opaque = json.loads(result[20:20 + length])["materials"]
        self.assertEqual(opaque, {"name": "opaque"})
        updated = changed["extras"]["azureRenderMaterial"]["sceneRefraction"]
        self.assertEqual(updated["texture"], 4)
        self.assertEqual(updated["distortionStrength"], fields["distortionStrength"])
        with self.assertRaises(ValueError):
            glass(raw[:-1], fields)

    def test_shadow_and_specular_have_independent_controls(self):
        props = {"class": "fabric", "specularInput": {"scale": .5},
                 "nprDiffuse": {"shadowScale": 1.35, "rimResponse": "view-facing"}}
        document = {"surface": {"materials": [{"extras": {"azureRenderMaterial": props}}]}}
        fields = {"shadowScale": 1.25, "specularScale": .55}
        adjusted = cloth(document, fields)["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
        self.assertEqual(adjusted["nprDiffuse"]["shadowScale"], 1.25)
        self.assertEqual(adjusted["specularInput"]["scale"], .55)
        self.assertEqual(props["nprDiffuse"]["shadowScale"], 1.35)
        with self.assertRaises(ValueError):
            cloth(document, dict(fields, specularScale=float("nan")))

    def test_receiver_boundary_and_idempotence(self):
        lights = [{"id": key, "shape": {"receivers": {"surfaces": False, "characters": True}}}
                  for key in self.profile["lights"]]
        scene = {"lights": lights, "renderSettings": {"exposure": 0}}
        original = copy.deepcopy(scene)
        result = lighting(scene, self.profile)
        self.assertEqual(scene, original)
        self.assertEqual(result, lighting(result, self.profile))
        self.assertEqual(result["renderSettings"]["exposure"], 0)
        lights[0]["shape"]["receivers"]["surfaces"] = True
        with self.assertRaises(ValueError):
            lighting(scene, self.profile)
        with self.assertRaises(ValueError):
            overlay(None, dict(self.profile, schemaVersion=2))


if __name__ == "__main__":
    unittest.main()
