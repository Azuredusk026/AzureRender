"""Check source-space translation, exact hierarchy binding and reversible poses."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest

from cli.assets.apply_clip_translation import apply_pose, read_pose


CLIP = """%YAML 1.1
%TAG !u! tag:unity3d.com,2011:
--- !u!74 &7400000
AnimationClip:
  m_PositionCurves:
  - path: sash
    curve:
      m_Curve:
      - {time: 0, value: {x: 0, y: 0, z: 0}}
      - {time: 1, value: {x: 1, y: 2, z: -0.3}}
"""


class ClipTranslationTests(unittest.TestCase):
    def test_endpoints_move_only_the_bound_parent(self):
        level = {"nodes": [
            {"id": "r", "name": "frame"},
            {"id": "s", "parentId": "r", "name": "sash", "components": {
                "azure.transform": {"data": {"translation": [0, 0, 0], "scale": [1, 2, 1]}}}},
            {"id": "mesh", "parentId": "s", "name": "sash"}]}
        updated = apply_pose(level, "r", "sash", read_pose(CLIP, "sash", "last"))
        transform = updated["nodes"][1]["components"]["azure.transform"]["data"]
        self.assertEqual(transform, {"translation": [1, 2, 0.3], "scale": [1, 2, 1]})
        self.assertEqual(apply_pose(updated, "r", "sash", read_pose(CLIP, "sash", "first")), level)
        self.assertEqual(updated["nodes"][2], level["nodes"][2])
        self.assertEqual(level["nodes"][1]["components"]["azure.transform"]["data"]["translation"], [0, 0, 0])

    def test_implicit_transform_on_animator_root(self):
        source = {"nodes": [{"id": "root"}]}
        posed = apply_pose(source, "root", "", [0, 2, 3])
        transform = posed["nodes"][0]["components"]["azure.transform"]
        self.assertEqual(transform["version"], 1)
        self.assertEqual(transform["data"], {"translation": [0, 2, 3],
                                             "rotation": [0, 0, 0], "scale": [1, 1, 1]})

    def test_rejects_unbound_or_ambiguous_nodes(self):
        level = {"nodes": [{"id": "r"}, {"id": "a", "parentId": "r", "name": "sash"},
                            {"id": "b", "parentId": "r", "name": "sash"}]}
        for path in ["sash", "absent"]:
            with self.assertRaises(ValueError):
                apply_pose(level, "r", path, [0, 0, 0])
        with self.assertRaises(ValueError):
            read_pose(CLIP, "absent", "last")
