"""Exercise the split publication path with a portable scene, without a style profile."""
from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from test_unity_import import HERE, augment_package, compile_project, read


class SourcePublication(unittest.TestCase):
    def test_assembly_preserves_mesh_content_and_reuses_the_same_input_snapshot(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            source = HERE / "fixture"
            package = root / "compiled"
            config = root / "runtime.json"
            config.write_text(json.dumps({"schemaVersion": 1, "refreshBoundMaterials": True}))
            scene = "Assets/Gallery.unity"
            report = compile_project(source, scene, package, runtime_config=config, preserve_unity_properties=True)
            files = {package / "assets" / row["mesh"] for row in report["bindings"]}
            before = {p: read(p).get("buffers") for p in files}
            assembled = augment_package(package, source, scene, config, materials_only=True)
            self.assertEqual(assembled["sourceMaterials"]["models"], len(files))
            self.assertNotIn("materialProfiles", assembled)
            from augment_package import finish_inventory
            pending = augment_package(package, source, scene, config, defer_inventory=True)
            self.assertTrue(pending["inventoryPending"])
            self.assertNotIn("outputs", pending)
            published = finish_inventory(package)
            self.assertNotIn("inventoryPending", published)
            with self.assertRaisesRegex(ValueError, "staged"):
                finish_inventory(package)
            self.assertEqual(published["sourceMaterials"], assembled["sourceMaterials"])
            self.assertTrue(published["materials"])
            for path in files:
                self.assertEqual(read(path).get("buffers"), before[path])
                self.assertEqual(published["outputs"]["assets/" + path.name], sha256(path.read_bytes()).hexdigest())
            with self.assertRaisesRegex(ValueError, "Material-only"):
                augment_package(package, source, scene, config, materials_only=True, prepare_only=True)
