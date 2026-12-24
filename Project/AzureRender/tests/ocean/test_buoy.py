"""核对共享浮标的轮廓、接缝、法线基和同网格平法线对照。"""

import base64
import io
import json
from pathlib import Path
import sys
import unittest

import numpy as np
from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "projects/OceanCloudsMesh"))
import buoy


def payload(record):
    return base64.b64decode(record["uri"].split(",", 1)[1], validate=True)


def pixels(record):
    with Image.open(io.BytesIO(payload(record))) as image:
        return np.array(image.convert("RGB"))


class BuoyTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.doc = json.loads(buoy.MODEL.read_bytes())
        buffer = payload(cls.doc["buffers"][0])

        def read(index):
            entry = cls.doc["accessors"][index]
            view = cls.doc["bufferViews"][entry["bufferView"]]
            dtype = {5123: "<u2", 5126: "<f4"}[entry["componentType"]]
            values = np.frombuffer(buffer, dtype=dtype, offset=view["byteOffset"],
                                   count=view["byteLength"] // np.dtype(dtype).itemsize)
            return values.reshape(entry["count"], -1)

        primitive, = cls.doc["meshes"][0]["primitives"]
        cls.material = cls.doc["materials"][primitive["material"]]
        cls.pos, cls.n, cls.t, cls.uv = (
            read(primitive["attributes"][key]) for key in ("POSITION", "NORMAL", "TANGENT", "TEXCOORD_0"))
        cls.tri = read(primitive["indices"]).reshape(-1, 3)

    def test_rebuild_and_mooring_eye(self):
        self.assertEqual(self.doc["asset"]["generator"], buoy.VERSION)
        for actual, expected in zip((self.pos, self.n, self.t, self.uv, self.tri.ravel()), buoy.mesh()):
            np.testing.assert_allclose(actual, expected, atol=1e-6)
        np.testing.assert_allclose(self.pos.min(axis=0), [-1.27, -1.328, -1.27], atol=.0001)
        np.testing.assert_allclose(self.pos.max(axis=0), [1.27, 2.91, 1.27], atol=.0001)
        # 在压盘下方留出螺栓高度，只取吊耳的下半环。
        eye = self.pos[self.pos[:, 1] <= -1.15] - [0, -1.15, 0]
        radius = np.linalg.norm(eye[:, :2], axis=1)
        np.testing.assert_allclose([radius.min(), radius.max(), abs(eye[:, 2]).max()],
                                   [.110, .178, .034], atol=.0001)

    def test_closed_hull(self):
        # 合并同位置不同 UV 的顶点后，主体内外侧各条边必须恰有两面相接。
        hull_size = sum(len(piece[0]) for piece in buoy.hull())
        triangles = self.tri[self.tri.min(axis=1) < hull_size]
        _, welded = np.unique(self.pos[:hull_size], axis=0, return_inverse=True)
        indices = welded.reshape(-1)[triangles]
        edges = np.stack([indices, np.roll(indices, 1, axis=1)], axis=-1).reshape(-1, 2)
        unique, count = np.unique(np.sort(edges, axis=1), axis=0, return_counts=True)
        np.testing.assert_array_equal(unique[count != 2], np.empty((0, 2)))

    def test_tangent_frame(self):
        tangent = self.t[:, :3]
        np.testing.assert_allclose(np.linalg.norm(self.n, axis=1), 1, atol=1e-6)
        np.testing.assert_allclose(np.linalg.norm(tangent, axis=1), 1, atol=1e-6)
        np.testing.assert_allclose((tangent * self.n).sum(axis=1), 0, atol=1e-6)
        np.testing.assert_array_equal(abs(self.t[:, 3]), 1)
        a, b, c = self.tri.T
        p, q = self.pos[b] - self.pos[a], self.pos[c] - self.pos[a]
        s, t = self.uv[b] - self.uv[a], self.uv[c] - self.uv[a]
        determinant = s[:, 0:1] * t[:, 1:2] - s[:, 1:2] * t[:, 0:1]
        self.assertTrue(np.all(abs(determinant) > 1e-8))
        face_n = np.cross(p, q)
        self.assertTrue(np.all(np.linalg.norm(face_n, axis=1) > 1e-8))
        face_t = (p * t[:, 1:2] - q * s[:, 1:2]) / determinant
        face_b = (q * s[:, 0:1] - p * t[:, 0:1]) / determinant
        bitangent = np.cross(self.n, tangent) * self.t[:, 3:4]
        for direction, attribute in ((face_n, self.n), (face_t, tangent), (face_b, bitangent)):
            alignment = (buoy.unit(direction)[:, None] * attribute[self.tri]).sum(axis=-1)
            self.assertGreater(float(alignment.min()), .7)

    def test_textures_and_flat_control(self):
        def source(field):
            return self.doc["textures"][field["index"]]["source"]

        pbr = self.material["pbrMetallicRoughness"]
        normal_id = source(self.material["normalTexture"])
        maps = self.doc["images"]
        color, packed, normal = (pixels(maps[i]) for i in (
            source(pbr["baseColorTexture"]), source(pbr["metallicRoughnessTexture"]), normal_id))
        for image in (color, packed, normal):
            self.assertEqual(image.shape, (2048, 2048, 3))
        glow = pixels(maps[source(self.material["emissiveTexture"])])
        first, last, _ = buoy.STRIPS["lens"]
        self.assertEqual(glow.shape, (256, 256, 3))
        rows = np.flatnonzero(glow.any(axis=(1, 2)))
        np.testing.assert_array_equal(rows, np.arange(first // 8, last // 8))
        self.assertGreater(np.ptp(packed[..., 1]), 80)
        self.assertGreater(np.ptp(packed[..., 2]), 150)
        for first, last, pad in buoy.STRIPS.values():
            for image in (color, packed, normal):
                self.assertTrue(np.all(image[first:first + pad] == image[first + pad]))
                self.assertTrue(np.all(image[last - pad:last] == image[last - pad - 1]))
            frame = normal[first + pad:last - pad].astype(np.float32) / 127.5 - 1
            self.assertGreater(frame[..., 2].min(), .7)
            self.assertGreater(frame[..., :2].std(), .015)
            np.testing.assert_allclose(np.linalg.norm(frame, axis=-1), 1, atol=.007)
        # 号牌面向 +Z，U 沿 +X，V 沿 -Y。
        front = (self.pos[:, 2] > .29) & (abs(self.pos[:, 0]) < .01) & (self.uv[:, 1] > 1152 / 2048)
        front &= self.uv[:, 1] < 1536 / 2048
        self.assertEqual(front.sum(), 2)
        self.assertTrue(np.all(self.t[front, 0] > .99))
        self.assertLess(np.diff(self.pos[front, 1])[0] * np.diff(self.uv[front, 1])[0], 0)
        self.assertGreater((color[1184:1504, 870:1178, 1] > 190).sum(), 10000)
        flat = buoy.flat_variant(self.doc)
        self.assertEqual(flat["buffers"], self.doc["buffers"])
        self.assertEqual(flat["materials"], self.doc["materials"])
        self.assertEqual([i for i, m in enumerate(maps) if m != flat["images"][i]], [normal_id])
        self.assertTrue(np.all(pixels(flat["images"][normal_id]) == [128, 128, 255]))


if __name__ == "__main__":
    unittest.main()
