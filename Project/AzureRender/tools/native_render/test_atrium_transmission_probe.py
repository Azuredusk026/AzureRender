import io
import json
import struct
import unittest

import numpy as np
from PIL import Image

from native_render.atrium_transmission_probe import (
    material_samples, partition, restore_glb, straight_color,
)


class TransmissionTests(unittest.TestCase):
    def test_disjoint_masks_keep_intersection_and_exclude_outside(self):
        region = np.array([1, 1, 1, 1, 0], bool)
        glass = np.array([1, 1, 0, 0, 1], bool)
        light = np.array([0, 1, 1, 0, 1], bool)
        masks = partition(region, glass, light)
        np.testing.assert_array_equal(sum(masks.values()), region)
        self.assertEqual(np.flatnonzero(masks["highlight"]).tolist(), [1])
        self.assertEqual(np.flatnonzero(masks["pane"]).tolist(), [0])
        with self.assertRaises(ValueError):
            partition(region, glass[:-1], light)
        with self.assertRaises(ValueError):
            partition(region, glass, light.astype(int))

    def test_channel_measurement_uses_inverted_rows(self):
        raw = np.arange(16, dtype=np.uint8).reshape(2, 2, 4)
        local = raw[::-1].copy()
        local[1, 0, 0] = 255
        result = material_samples(raw, local)
        self.assertEqual(result["peak"], [255, 0, 0, 0])
        self.assertEqual(result["mean"], [63.75, 0, 0, 0])
        self.assertEqual(result["different"], [1, 0, 0, 0])

    def setUp(self):
        self.native = np.array([[[251, 128, 10, 9], [4, 3, 2, 255]]], dtype=np.uint8)
        self.local = np.array([[[8, 4, 0, 9], [4, 3, 2, 255]]], dtype=np.uint8)

    def test_recover_source_rgb_without_dividing_rounded_bytes(self):
        restored = straight_color(self.local, self.native)
        np.testing.assert_array_equal(restored, self.native)
        for channel in range(4):
            altered = self.local.copy()
            altered[0, 0, channel] += 1
            with self.assertRaises(ValueError):
                straight_color(altered, self.native)
        with self.assertRaises(ValueError):
            straight_color(self.local[:, 1:], self.native[:, 1:])

    def test_repack_preserves_unrelated_binary_data(self):
        stream = io.BytesIO()
        Image.fromarray(self.local).save(stream, "PNG")
        image = stream.getvalue()
        payload = b"mesh" + image + bytes(-len(image) % 4) + b"tail"
        doc = dict(buffers=[dict(byteLength=len(payload))], textures=[dict(source=0)],
                   materials=[dict(pbrMetallicRoughness=dict(baseColorTexture=dict(index=0)))],
                   images=[dict(mimeType="image/png", bufferView=1)], bufferViews=[
                       dict(byteLength=4), dict(byteOffset=4, byteLength=len(image)),
                       dict(byteOffset=len(payload) - 4, byteLength=4)])
        body = json.dumps(doc).encode()
        body += b" " * (-len(body) % 4)
        raw = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(body) + len(payload), len(body), b"JSON")
        result = restore_glb(raw + body + struct.pack("<I4s", len(payload), b"BIN\0") + payload,
                             self.native)
        length, size = struct.unpack_from("<II", result, 8)
        self.assertEqual(length, len(result))
        view = json.loads(result[20:20 + size])["bufferViews"]
        binary = result[28 + size:]
        self.assertEqual(binary[:4], b"mesh")
        self.assertEqual(binary[view[2]["byteOffset"]:], b"tail")
        self.assertEqual(view[2]["byteOffset"] % 4, 0)
        decoded = Image.open(io.BytesIO(binary[4:4 + view[1]["byteLength"]]))
        np.testing.assert_array_equal(np.asarray(decoded), self.native)
