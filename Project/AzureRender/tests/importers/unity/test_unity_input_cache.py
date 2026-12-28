"""Content keys, malformed checkpoints and deterministic Unity YAML reuse."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_source import Project


class SceneInputCache(unittest.TestCase):
    def test_cache_hit_reads_source_and_invalidates_on_byte_change(self):
        from unity_input_cache import prime
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            assets = root/"Assets"
            assets.mkdir()
            path = assets/"Example.unity"
            target = root/"scene.data"
            path.write_text("--- !u!1 &21\nGameObject:\n  m_Name: one\n", encoding="utf-8")
            original = Project(root)
            self.assertFalse(prime(original, path, target))
            warmed = Project(root)
            with patch("unity_source.load_document", side_effect=AssertionError("parsed a cached object")):
                self.assertTrue(prime(warmed, path, target))
            self.assertEqual(original.objects(path), warmed.objects(path))
            self.assertEqual(original.dependencies, warmed.dependencies)
            target.write_bytes(target.read_bytes()[:-2])
            self.assertFalse(prime(Project(root), path, target))
            path.write_text("--- !u!1 &21\nGameObject:\n  m_Name: two\n", encoding="utf-8")
            changed = Project(root)
            self.assertFalse(prime(changed, path, target))
            self.assertEqual(changed.objects(path)["21"].data["m_Name"], "two")
            with self.assertRaises(ValueError):
                prime(changed, path, path)
            with self.assertRaises(ValueError):
                prime(changed, path, assets/"inside.data")
