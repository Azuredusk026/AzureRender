"""Analytical checks for the paired primary and paint UV domains."""
import io
import json
import struct
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from .atrium_surface_layers import (combine, floor_textures, inspect, level, linear, material_maps,
                                   pack, sample_repeat, srgb, unpainted)


class SurfaceTests(unittest.TestCase):
    def test_profile_follows_image_index_instead_of_order(self):
        pbr = dict(baseColorTexture=dict(index=1), metallicRoughnessTexture=dict(index=0))
        material = dict(pbrMetallicRoughness=pbr, normalTexture=dict(index=2))
        surface = dict(textures=[dict(source=i) for i in (2, 0, 1)], materials=[material])
        doc = dict(surface=surface, textures={str(i): dict(asset=name)
                                              for i, name in enumerate(["base", "normal", "orm"])})
        self.assertEqual(floor_textures(doc), ["base", "normal", "orm"])
        surface["textures"][2]["source"] = 2
        with self.assertRaises(ValueError):
            floor_textures(doc)

    def test_bad_chain_and_mixed_transform(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "42-10.dat").write_bytes(bytes(12))
            for mip, size in ((-1, 2048), (10, 1024), (11, 1024), (1, 123)):
                with self.subTest(mip=mip, size=size), self.assertRaises(ValueError):
                    level(root, 42, mip, size)
            with self.assertRaises(ValueError):
                material_maps(root, [1, 2, 3], self.cb, tiled=True)

    def setUp(self):
        self.cb = np.zeros((32, 4), np.float32)
        self.cb[0] = [1, 0, .2, .6]
        self.cb[3, 3] = 1
        self.cb[4, 2] = 1.25
        self.cb[8] = [1, 1, 1, 1]
        self.cb[28:31] = [[1, 0, 0, .5], [0, 1, 0, .25], [0, 0, 1, .75]]
        self.cb[22, 1], self.cb[23, 0], self.cb[23, 3] = .7, .6, .3
        self.cb[24, :3] = .3, .8, .2
        self.base = np.array([[.8, .4, .1, .5]])
        self.packed = np.array([[.5, .8, .25, 1.]])

    def test_order_and_channels(self):
        a, n, r, m = combine(self.base, self.packed, np.ones((1, 3)), self.cb)
        initial = np.array([1., .5, .125, .3, .5])
        blue = .25*initial+.75*np.array([0, 0, 1, .3, .2])
        green = .75*blue+.25*np.array([0, 1, 0, .6, .8])
        final = .5*green+.5*np.array([1, 0, 0, .7, .3])
        np.testing.assert_allclose(np.r_[a[0], r[0], m[0]], final)
        np.testing.assert_allclose(n[0], [0, -.6, .8])

    def test_saturation_deadband_and_unpainted_equivalence(self):
        self.packed[0, 0] = .505
        self.base[0, 0] = .9
        a = combine(self.base, self.packed, None, self.cb)
        b = combine(self.base, self.packed, np.zeros((1, 4)), self.cb)
        for u, v in zip(a, b, strict=True):
            np.testing.assert_array_equal(u, v)
        self.assertEqual(a[0][0, 0], 1)
        self.assertEqual(a[1][0, 0], 0)
        self.assertAlmostEqual(a[2][0], .3)

    def test_chart_footprint_includes_repeat_boundary(self):
        m = np.zeros((16, 16, 4), np.uint8)
        m[..., 3] = 255
        uv = np.array([[0, 0], [.05, .05], [.1, 0], [.4, .4], [.5, .55], [.6, .5]])
        t = np.array([[0, 1, 2], [3, 4, 5], [3, 3, 3]])
        m[0, -1, 0] = 1
        m[8, 8, 2] = 1
        np.testing.assert_array_equal(unpainted(m, uv, t, 1), [False, False, True])
        np.testing.assert_array_equal(unpainted(m, uv, t, 0), [True, False, True])
        with self.assertRaises(ValueError):
            unpainted(m, uv-.1, t)
        with self.assertRaises(ValueError):
            unpainted(m, uv, t-1)

    def test_sixfold_alias_and_transfer(self):
        a = np.arange(16*16*4, dtype=np.float32).reshape(16, 16, 4)
        uv = np.array([[.5, .5], [16.5, .5], [-.5, -.5]])/16
        np.testing.assert_array_equal(sample_repeat(a, uv), np.array([a[0, 0], a[0, 0], a[-1, -1]]))
        np.testing.assert_array_equal(sample_repeat(a, uv*6), sample_repeat(a, (uv+1/6)*6))
        x = np.arange(256)/255
        np.testing.assert_allclose(srgb(linear(x)), x, atol=1e-7)

    def test_alignment_and_binary_size(self):
        raw = pack({"asset": {"version": "2.0"}}, bytearray(b"xyz"))
        stream = io.BytesIO(raw)
        fmt, version, total, size, kind = struct.unpack("<4s4I", stream.read(20))
        self.assertEqual((fmt, version, total, size % 4, kind), (b"glTF", 2, len(raw), 0, 0x4E4F534A))
        self.assertEqual(json.loads(stream.read(size))["buffers"][0]["byteLength"], 3)
        self.assertEqual(struct.unpack("<2I", stream.read(8)), (4, 0x004E4942))
        self.assertEqual(stream.read(), b"xyz\0")

    def test_reject_different_capture_and_unverified_transform(self):
        with TemporaryDirectory() as tmp:
            directory = Path(tmp)
            (directory / "receipt.json").write_text('{"status": "passed", "frame": 12}', encoding="utf-8")
            with self.assertRaises(ValueError):
                inspect(directory, 19)
        self.cb[25, 0] = .1
        with self.assertRaises(ValueError):
            combine(self.base, self.packed, None, self.cb)


if __name__ == "__main__":
    unittest.main()
