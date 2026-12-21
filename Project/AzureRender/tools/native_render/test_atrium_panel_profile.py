import unittest
from unittest.mock import patch

import numpy as np

from . import atrium_panel_profile as panel


class PanelBindingTests(unittest.TestCase):
    def setUp(self):
        self.cb = np.zeros((13, 4), dtype=np.float32)
        self.cb[11:13, :2] = 1
        self.cb[3, 3] = self.cb[4, 2] = 1
        self.cb[8] = [.125, .25, .5, 1]
        self.slot = {"baseColorTexture": {"index": 2}, "metallicRoughnessTexture": {"index": 1}}
        self.doc = {"materials": [{"name": "M_mod_map01_zmdbuliding+1_002_23", "pbrMetallicRoughness": self.slot}],
                    "textures": [{"source": 0}, {"source": 1}, {"source": 2}],
                    "images": [{}, {"bufferView": 0}, {"bufferView": 1}], "bufferViews": [{}, {}]}

    def test_factor_is_linear(self):
        self.assertEqual(panel.binding(self.cb), [.125, .25, .5, 1])

    def test_transformed_uv_invalid_source_or_tint(self):
        for i, j, value in [(2, 3, 1), (3, 0, 1), (11, 2, 1), (12, 0, 0), (8, 0, float("nan")),
                            (8, 1, -.1), (8, 2, 1.1), (8, 3, .5)]:
            raw = self.cb.copy()
            raw[i, j] = value
            with self.subTest(i=i, j=j), self.assertRaises(ValueError):
                panel.binding(raw)

    def test_slot_and_backing_image_cannot_be_reused(self):
        rgb = np.zeros((2048, 2048, 3), np.uint8)
        with self.assertRaisesRegex(ValueError, "invalid image"):
            panel.updated(self.doc, b"", rgb[:32], panel.binding(self.cb))
        self.doc["textures"][0]["source"] = 2
        with self.assertRaisesRegex(ValueError, "Shared"):
            panel.updated(self.doc, b"", rgb, panel.binding(self.cb))
        self.slot["baseColorTexture"]["texCoord"] = 1
        with self.assertRaisesRegex(ValueError, "slots"):
            panel.updated(self.doc, b"", rgb, panel.binding(self.cb))

    def test_updates_only_color_and_keeps_metallic_texture(self):
        rgb = np.zeros((2048, 2048, 3), np.uint8)
        with patch.object(panel, "pack", side_effect=lambda doc, binary: (doc, binary)):
            changed, binary = panel.updated(self.doc, b"ABC", rgb, panel.binding(self.cb))
        self.assertEqual(changed["images"][1], {"bufferView": 0})
        self.assertEqual(self.slot["metallicRoughnessTexture"], {"index": 1})
        self.assertEqual(self.slot["baseColorFactor"], [.125, .25, .5, 1])
        self.assertEqual(changed["bufferViews"][-1]["byteOffset"], 4)
        self.assertEqual(binary[:8], b"ABC\0\x89PNG")


    def test_mip_uses_paired_texel_spacing(self):
        texels = np.zeros((4, 4, 3), np.float32)
        texels[0, 0] = 1
        uv = np.tile([[.125, .125]], (4, 1))
        sampled = panel._trilinear(texels, uv, np.array([-1., .5, 1., 2.]))
        # At level 1 the original texel centre lies a quarter texel before the new centre.
        coarse = .25 * .75 ** 2
        np.testing.assert_allclose(sampled[:, 0], [1, (1 + coarse) / 2, coarse, .0625])

    def test_unique_neighbors_at_edges(self):
        owners = np.zeros((1440, 2560), np.int32)
        owners[5:18, 5:18] = 89
        data = {"x": np.array([10, 11, 10, 11]), "y": np.array([10, 10, 11, 11]),
                "uv": np.zeros((4, 2))}
        self.assertTrue(panel._paired_samples(data, owners)[3].all())
        duplicated = {k: np.concatenate([v, v[:1]]) for k, v in data.items()}
        np.testing.assert_array_equal(panel._paired_samples(duplicated, owners)[3],
                                      [False, False, False, True, False])
        data["x"][0] = -1
        with self.assertRaisesRegex(ValueError, "visible coordinates"):
            panel._paired_samples(data, owners)
