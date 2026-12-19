"""Check the rendering overlay on two independently authored CC0 projects."""
from copy import deepcopy
import json
import unittest

from native_render.atrium_workshop import PROFILE, PUBLIC, apply_finish, apply_lighting, asset_names


class LightingOverlayTests(unittest.TestCase):
    def setUp(self):
        self.profile = json.loads(PROFILE.read_bytes())

    def test_preserves_existing_actors_cameras_and_physics(self):
        for name in ("course", "loading-bay"):
            with self.subTest(name=name):
                source = json.loads((PUBLIC / f"assets/{name}.azurelevel").read_bytes())
                original = deepcopy(source)
                result = apply_lighting(source, self.profile)
                self.assertEqual(source, original)
                self.assertEqual(result["nodes"][:len(source["nodes"])], source["nodes"])
                self.assertEqual(result["resources"], source["resources"])
                self.assertFalse(result["renderSettings"]["platform"])
                self.assertEqual(len(result["lights"]), 2)

    def test_rejects_camera_and_foreign_resources(self):
        for key in ("sourceJitterPixels", "gradeLut", "cameraFar", "platform"):
            profile = deepcopy(self.profile)
            profile["renderSettings"][key] = True
            with self.assertRaises(ValueError):
                apply_lighting(dict(sceneType="character", nodes=[]), profile)

    def test_conflicting_content(self):
        for level in (dict(lights=[{}]), dict(renderSettings={"exposure": 1}),
                      dict(nodes=[{"id": self.profile["lights"][0]["nodeId"]}])):
            with self.assertRaises(ValueError):
                apply_lighting({"sceneType": "character", "nodes": [], **level}, self.profile)

    def test_direction_and_asset_scope(self):
        self.profile["lights"][0]["shape"]["direction"] = [0, 0, 0]
        with self.assertRaises(ValueError):
            apply_lighting(dict(sceneType="character", nodes=[]), self.profile)
        for ref in ("assets:/../secret", "assets:/C:/root", "assets:/sub/x", "assets:/.."):
            with self.assertRaises(ValueError):
                list(asset_names(ref))

    def test_material_geometry_preserved(self):
        for name, patch in self.profile["materials"].items():
            gltf = json.loads((PUBLIC / "assets" / name).read_bytes())
            original = deepcopy(gltf)
            result = apply_finish(gltf, patch)
            self.assertEqual(original, gltf)
            self.assertNotEqual(result["materials"], gltf["materials"])
            self.assertEqual(dict(result, materials=gltf["materials"]), gltf)
            for invalid in ({"roughnessFactor": -1}, {"metallicFactor": True},
                            {"baseColorFactor": [1, 1]}, {"emissiveFactor": [0, 0, float("nan")]}):
                with self.assertRaises(ValueError):
                    apply_finish(gltf, invalid)
