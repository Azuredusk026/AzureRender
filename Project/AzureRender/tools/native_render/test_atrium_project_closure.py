import json
from pathlib import Path
import struct
import tempfile
import unittest

from .atrium_project_closure import PROJECT, digest, linked_model_files, permitted_omissions, restrict


class ProjectClosureTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.lab = Path(temp.name)
        self.manifest = self.lab / "input.json"
        self.manifest.write_text("{}", encoding="utf8")
        self.staged = digest(self.manifest)
        self.paths = {}
        self.uid = "12345678-1234-5678-9012-123456789012"
        self.unused_id = "abcdef01-1234-5678-9012-123456789012"
        self.write(PROJECT, dict(mounts=[dict(name="art", path="assets")],
                                 startupScene="art:/scene.azurelevel"))
        self.scene = "project/assets/scene.azurelevel"
        self.write(self.scene, dict(resources=[self.uid]))
        self.meta = "project/assets/model.glb.azmeta"
        self.write(self.meta, dict(id=self.uid))
        self.model = "project/assets/model.glb"
        chunk = json.dumps(dict(images=[dict(uri="map.png")])).encode("ascii")
        self.write(self.model, struct.pack("<4sIII4s", b"glTF", 2, len(chunk)+20, len(chunk), b"JSON")+chunk)
        self.map = "project/assets/map.png"
        self.write(self.map, b"sample")
        self.unused = "project/assets/unused.png"
        self.write(self.unused, b"other")
        self.write(self.unused+".azmeta", dict(id=self.unused_id))

    def write(self, key, content):
        file = self.lab / key
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_bytes(content if isinstance(content, bytes) else json.dumps(content).encode("utf8"))
        self.paths[key] = file

    def run_profile(self, names, signature=None):
        files = {k: (v, digest(v)) for k, v in self.paths.items()}
        file = self.lab / "closure.json"
        file.write_text(json.dumps(dict(schemaVersion=1, manifest=self.staged,
                                        omitted=sorted(names))), encoding="utf8")
        return restrict(files, self.lab, signature or digest(file), set())

    def test_different_project(self):
        self.manifest.write_text('{"scene":"other"}', encoding="utf8")
        with self.assertRaises(ValueError):
            self.run_profile({self.unused, self.unused+".azmeta"})

    def test_uppercase_model_safeguards_referenced_image(self):
        self.write("project/assets/source.GLTF", dict(images=[dict(uri="unused.png")]))
        self.assertFalse(permitted_omissions(self.paths, set()))

    def test_glb_mount_uuid_and_pair(self):
        omitted = permitted_omissions(self.paths, set())
        self.assertEqual(omitted, [self.unused, self.unused+".azmeta"])
        self.assertEqual(set(self.run_profile(omitted)), set(self.paths)-set(omitted))
        with self.assertRaises(ValueError):
            self.run_profile([self.unused])

    def test_pinned_and_unknown_sources(self):
        self.write("project/assets/extra.geom", b"opaque")
        self.assertFalse(permitted_omissions(self.paths, {self.unused}))

    def test_changed_profile_or_live_texture(self):
        with self.assertRaises(ValueError):
            self.run_profile([], "0"*64)
        with self.assertRaises(ValueError):
            self.run_profile([self.map])

    def test_stale_sidecar_references_fail(self):
        del self.paths[self.unused]
        self.assertEqual(permitted_omissions(self.paths, set()), [self.unused+".azmeta"])
        self.write(self.scene, dict(resources=[self.unused_id]))
        with self.assertRaises(ValueError):
            permitted_omissions(self.paths, set())

    def test_reject_duplicate_ids_and_external_references(self):
        self.write(self.unused+".azmeta", dict(id=self.uid))
        with self.assertRaises(ValueError):
            permitted_omissions(self.paths, set())
        for uri in ("/map.png", "../map.png", "A:/map.png", "map%2f.png", "folder\\name"):
            with self.subTest(uri=uri), self.assertRaises(ValueError):
                list(linked_model_files(self.model, dict(images=[dict(uri=uri)])))

    def test_missing_model_image(self):
        del self.paths[self.map]
        with self.assertRaises(ValueError):
            permitted_omissions(self.paths, set())

    def test_gltf_external_buffer_and_inline_content(self):
        model = "project/assets/example.gltf"
        self.write(model, dict(buffers=[dict(uri="data:text/plain,abcd"), dict(uri="unused.png")]))
        self.assertFalse(permitted_omissions(self.paths, {model}))


if __name__ == "__main__":
    unittest.main()
