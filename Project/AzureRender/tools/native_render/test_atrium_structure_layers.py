"""Contracts for independently rebuilding the atrium structure material layers."""
import copy
import io
import json
import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np
from PIL import Image

from . import atrium_structure_layers as layers


class StructureLayersTests(unittest.TestCase):
    def setUp(self):
        self.cb = np.zeros((13, 4), "f")
        self.cb[3, 3] = self.cb[4, 2] = 1
        self.cb[0, 2:4] = [.25, .75]
        self.cb[8, :3] = [.5, 1, 0]
        self.base = np.array([[[255, 101, 45, 37], [255, 112, 75, 80]]], "u1")
        self.packed = np.array([[[227, 90, 0, 42], [112, 153, 255, 0]]], "u1")
        self.doc = {
            "buffers": [{"byteLength": 8}],
            "bufferViews": [{"buffer": 0, "byteLength": 4},
                            {"buffer": 0, "byteOffset": 4, "byteLength": 4}],
            "images": [{"bufferView": 0, "mimeType": "image/png"}],
            "accessors": [{"bufferView": 1}],
        }

    def maps(self, roughness=True):
        return layers.simple_maps(self.base, self.packed, self.cb, roughness=roughness)

    def test_linear_tint_opaque_alpha_and_packed_channels(self):
        before = self.base.copy()
        result = self.maps()
        self.assertEqual(result[2].tolist(), [[[188, 101, 0, 255], [188, 112, 0, 255]]])
        self.assertEqual(result[3].tolist(), [[[255, 64, 37, 255], [255, 191, 80, 255]]])
        self.assertTrue(np.array_equal(before, self.base))
        self.assertEqual(set(self.maps(False)), {2})

    def test_unrecognized_layout_or_control_does_not_guess(self):
        self.cb[4, 0] = 1
        with self.assertRaisesRegex(ValueError, "switches"):
            self.maps()
        self.cb[4, 0] = 0
        self.packed = self.packed[:, :, :3]
        with self.assertRaisesRegex(ValueError, "RGBA8"):
            self.maps()

    def test_private_image_repacking_preserves_aligned_geometry(self):
        blob = layers.replace_images(self.doc, b"1234mesh", {0: self.base})
        magic, version, length, size, tag = struct.unpack_from("<4s4I", blob)
        self.assertEqual((magic, version, length, tag), (b"glTF", 2, len(blob), 0x4E4F534A))
        doc = json.loads(blob[20:20+size])
        data = blob[28+size:]
        start = doc["bufferViews"][1]["byteOffset"]
        self.assertEqual(start % 4, 0)
        self.assertEqual(data[start:], b"mesh")
        with Image.open(io.BytesIO(data[:doc["bufferViews"][0]["byteLength"]])) as image:
            self.assertTrue(np.array_equal(self.base, np.asarray(image)))

    def test_shared_image_views_and_invalid_ranges_are_rejected(self):
        for doc in [dict(self.doc, images=self.doc["images"]*2),
                    dict(self.doc, accessors=[{"bufferView": 0}]),
                    dict(self.doc, buffers=[{"uri": "external"}])]:
            with self.assertRaises(ValueError):
                layers.replace_images(copy.deepcopy(doc), b"1234mesh", {0: self.base})
        with self.assertRaisesRegex(ValueError, "buffer range"):
            layers.replace_images(self.doc, b"short", {0: self.base})

    def test_binding_identity_is_verified_before_opening_assets(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            frame = {"frame": 3534, "status": "passed", "events": {
                "5288": {"stages": {"5288-ps": {"binary": layers.PAINT, "resources": {}}}}}}
            receipt = root / "receipt.json"
            receipt.write_text(json.dumps(frame), "utf8")
            with self.assertRaisesRegex(ValueError, "draw bindings"):
                layers.inspect(root, root, 16)
            with self.assertRaisesRegex(ValueError, "mesh"):
                layers.rebuild(receipt, root, root, 16)
            frame["frame"] -= 1
            receipt.write_text(json.dumps(frame), "utf8")
            with self.assertRaisesRegex(ValueError, "capture"):
                layers.inspect(root, root, 16)


if __name__ == "__main__":
    unittest.main()
