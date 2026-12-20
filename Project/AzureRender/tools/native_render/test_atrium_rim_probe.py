"""Submesh offsets, light masks and glTF emission profiles."""

import json
import struct
import unittest

import numpy as np

from .atrium_rim_probe import local_indices, maps
from .atrium_structure_probe import encode


class RimTests(unittest.TestCase):
    def setUp(self):
        self.cb = np.zeros((27, 4), dtype=np.float32)
        self.cb[0, 0] = self.cb[0, 3] = self.cb[3, 3] = self.cb[4, 2] = self.cb[22, 1] = 1
        self.cb[8] = 1
        self.cb[11] = self.cb[12] = [1, 1, 0, 0]
        self.cb[24] = [15, 7.5, 0, 1]
        self.cb[26] = [1, 3, 0, 0]
        self.base = np.full((65, 3, 4), [90, 110, 188, 22], np.uint8)
        self.packed = np.full_like(self.base, [128, 127, 89, 0])
        self.packed[..., 3] = [0, 128, 255]
        self.streams = [np.eye(3), np.eye(3), np.ones((3, 4)), np.zeros((3, 2)),
                        np.array([[0, 1, 2]], dtype=np.uint16)]

    def test_shared_index_range(self):
        idx = (np.arange(84, dtype=np.uint16) % 38) + 180
        np.testing.assert_array_equal(local_indices(idx).ravel(), idx-180)
        for invalid in (idx-1, idx+1, idx[:-3], idx.astype(np.int16), np.minimum(idx, 216)):
            with self.assertRaises(ValueError):
                local_indices(invalid)

    def test_light_mask_separate_from_metalness(self):
        layers, strength = maps(self.base, self.packed, self.cb)
        self.assertEqual(strength, 15.)
        np.testing.assert_array_equal(layers[0][..., :3], self.base[..., :3])
        np.testing.assert_array_equal(layers[1][0, 0], [128, 128, 255, 255])
        np.testing.assert_array_equal(layers[2][0, 0], [255, 89, 22, 255])
        np.testing.assert_array_equal(layers[3][-1, :, :3], [[0, 0, 0], [188, 137, 0], [255, 188, 0]])

    def test_reject_unknown_mapping(self):
        for row, col, value in [(3, 0, 1), (11, 1, 0), (22, 3, .5), (26, 1, 2), (24, 0, -1)]:
            cb = self.cb.copy()
            cb[row, col] = value
            with self.assertRaises(ValueError):
                maps(self.base, self.packed, cb)
        with self.assertRaises(ValueError):
            maps(self.base[:-1], self.packed, self.cb)

    def test_optional_emission_texture(self):
        layers, strength = maps(self.base, self.packed, self.cb)

        def document(raw):
            size = struct.unpack_from("<I", raw, 12)[0]
            return json.loads(raw[20:20+size])

        old = document(encode(self.streams, layers[:3], "test"))
        doc = document(encode(self.streams, layers, "test", emission_strength=strength))
        self.assertNotIn("extensionsUsed", old)
        self.assertNotIn("emissiveTexture", old["materials"][0])
        self.assertEqual(doc["meshes"], old["meshes"])
        mat = doc["materials"][0]
        ext, = doc["extensionsUsed"]
        self.assertEqual(ext, "KHR_materials_emissive_strength")
        self.assertEqual(mat["emissiveTexture"]["index"], 3)
        self.assertEqual(mat["extensions"][ext]["emissiveStrength"], 15.)
        for invalid in (-1., 0., float("inf"), float("nan")):
            with self.assertRaises(ValueError):
                encode(self.streams, layers, "test", emission_strength=invalid)
        with self.assertRaises(ValueError):
            encode(self.streams, layers[:3], "test", emission_strength=strength)


if __name__ == "__main__":
    unittest.main()
