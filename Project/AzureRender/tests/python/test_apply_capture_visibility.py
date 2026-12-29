import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import unittest

from cli.assets.apply_capture_visibility import apply_capture


class CaptureVisibilityTests(unittest.TestCase):
    def setUp(self):
        self.level = {"sceneImports": {"room": {"nodeMap": {"batch-3": "shell", "node-9": "moon"}}},
                      "nodes": [{"id": "shell", "resourceId": "model", "components": {"azure.renderable": {
                          "type": "azure.renderable", "version": 1, "data": {"primitiveIndex": 2, "visible": True}}}},
                                {"id": "moon", "resourceId": "model", "components": {}},
                                {"id": "unrelated", "components": {"keep": 1}}]}
        self.paths = {"batch-3": "World/Cloud/Shell", "node-9": "World/Cloud/Moon"}
        self.night = {"metadataOnly": False, "activeObjects": ["World", "World/Night"], "renderers": []}

    def test_inactive_batch_and_active_offscreen_renderer(self):
        before = copy.deepcopy(self.level)
        night = apply_capture(self.level, "room", self.paths, self.night)
        self.assertEqual(self.level, before)
        self.assertEqual(night["nodes"][0]["components"]["azure.renderable"]["data"],
                         {"primitiveIndex": 2, "visible": False})
        self.assertEqual(night["nodes"][2], before["nodes"][2])
        cloudy = {"metadataOnly": False, "activeObjects": ["World", "World/Cloud", *self.paths.values()],
                  "renderers": [{"path": self.paths["batch-3"], "enabled": False, "visible": True},
                                {"path": self.paths["node-9"], "enabled": True, "visible": False}]}
        changed = apply_capture(night, "room", self.paths, cloudy)
        self.assertFalse(changed["nodes"][0]["components"]["azure.renderable"]["data"]["visible"])
        self.assertTrue(changed["nodes"][1]["components"]["azure.renderable"]["data"]["visible"])
        self.assertEqual(apply_capture(changed, "room", self.paths, cloudy), changed)

    def test_ambiguous_or_incomplete_source_is_rejected(self):
        path = self.paths["node-9"]
        renderer = {"path": path, "enabled": True}
        for frame in (dict(self.night, metadataOnly=True), dict(self.night, activeObjects=[]),
                      dict(self.night, activeObjects=["World", path]),
                      dict(self.night, activeObjects=["World", path], renderers=[renderer, renderer]),
                      dict(self.night, renderers=[renderer])):
            with self.assertRaises(ValueError):
                apply_capture(self.level, "room", self.paths, frame)
        with self.assertRaises(ValueError):
            apply_capture(self.level, "room", {"missing": path}, self.night)


if __name__ == "__main__":
    unittest.main()
