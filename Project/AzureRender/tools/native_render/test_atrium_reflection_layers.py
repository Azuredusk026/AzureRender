import copy
import json
import tempfile
import unittest
from pathlib import Path

from . import atrium_reflection_layers as layers


class ReflectedLayerTests(unittest.TestCase):
    def setUp(self):
        self.surface = {"lighting": "unlit", "fogMode": "scene", "tint": [1, 2, 1, 1],
                        "layers": [{"texture": 1}], "clock": {"offset": .2}}
        self.doc = {"meshes": [{"primitives": [{"material": 0}]}],
                    "materials": [{"alphaMode": "BLEND",
                                   "extras": {"azureRenderMaterial": {"surface": self.surface}}}]}

    def test_surface_and_geometry_survive(self):
        before = copy.deepcopy(self.doc)
        actual = json.loads(layers.bind(self.doc))
        self.assertEqual(self.doc, before)
        surface = actual["materials"][0]["extras"]["azureRenderMaterial"]["surface"]
        self.assertEqual(surface.pop("submission"), "projected-reflection")
        self.assertEqual(actual, before)

    def test_no_implicit_reclassification(self):
        for change in [{"submission": "projected-history"}, {"composite": "additive"}, {"lighting": "scene"}]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                old = self.surface.copy()
                self.surface.update(change)
                try:
                    layers.bind(self.doc)
                finally:
                    self.surface.clear()
                    self.surface.update(old)
        self.doc["materials"][0]["alphaMode"] = "OPAQUE"
        with self.assertRaises(ValueError):
            layers.bind(self.doc)

    def test_unbound_primitive_is_rejected(self):
        self.doc["meshes"][0]["primitives"].append({"material": 1})
        with self.assertRaises(ValueError):
            layers.bind(self.doc)

    def test_catalog_is_disjoint_and_immutable(self):
        keys = [key for values in layers.GROUPS.values() for key in values]
        self.assertEqual(sorted(keys), sorted(layers.INPUTS))
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for groups in ([], ["bands", "bands"], ["other"]):
                with self.assertRaises(ValueError):
                    layers.assemble(root, groups)
            first = root/layers.INPUTS[layers.GROUPS["bands"][0]][0]
            first.parent.mkdir()
            first.write_text("{}", "utf8")
            with self.assertRaisesRegex(ValueError, "emitter input"):
                layers.assemble(root, ["bands"])


if __name__ == "__main__":
    unittest.main()
