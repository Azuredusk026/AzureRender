"""Keep raster evidence aligned with the mesh actually mounted by the selected level."""
import json
from pathlib import Path
import tempfile
import unittest


class RuntimeAvatar(unittest.TestCase):
    def test_clip_count_follows_exclusive_choices_not_skin_only_groups(self):
        from player_evidence import expected_animations
        report = {"bindings": [{"mesh": "base.gltf", "clips": 5}, {"mesh": "base.gltf", "clips": 5},
                               {"mesh": "tree.gltf", "clips": 1}]}
        self.assertEqual(expected_animations(report), 6)
        report["runtimeAdapters"] = {"outfits": {
            "hats": {"node": "avatar", "parameter": "Hat", "count": 3},
            "skins": {"nodes": ["x", "y"], "count": 2}}}
        self.assertEqual(expected_animations(report), 9)

    def test_uses_bound_mesh_and_rejects_inconsistent_or_outside_paths(self):
        from player_evidence import mounted_avatar
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            assets = root / "assets"
            assets.mkdir()
            descriptor = root / "project.azureproject"
            descriptor.write_text(json.dumps({"startupScene": "assets:/preview.azurelevel"}))
            resource = {"id": "rig", "asset": "assets:/extra.gltf"}
            level = {"nodes": [{"id": "avatar", "resourceId": "rig"}], "resources": [resource]}
            scene = assets / "preview.azurelevel"
            scene.write_text(json.dumps(level))
            model = {"animations": [{}, {}, {}]}
            mesh = assets / "extra.gltf"
            mesh.write_text(json.dumps(model))
            report = {"bindings": [{"node": "avatar", "mesh": "base.gltf", "clips": 1}],
                      "runtimeAdapters": {"outfits": {"gear": {"node": "avatar", "parameter": "Gear", "count": 2}}}}
            self.assertEqual(mounted_avatar(descriptor, report, "avatar"), model)
            mesh.write_text(json.dumps({"animations": [{}]}))
            with self.assertRaises(ValueError):
                mounted_avatar(descriptor, report, "avatar")
            resource["asset"] = "assets:/../outside.gltf"
            scene.write_text(json.dumps(level))
            with self.assertRaises(ValueError):
                mounted_avatar(descriptor, report, "avatar")


if __name__ == "__main__":
    unittest.main()
