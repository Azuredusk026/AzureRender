import json
import struct
import tempfile
import unittest
from pathlib import Path

import numpy as np

from native_render.atrium_sign_probe import depth_hits, emit_replay, sign_streams, tint_glb


class SignTests(unittest.TestCase):
    def test_changed_centres_require_coverage_and_reversed_depth(self):
        clip = [[-1, -1, .5, 1], [1, -1, .5, 1], [-1, 1, .5, 1]]
        z = np.array([[.5, .6], [.2, .1]])
        covered, passed = depth_hits(clip, [0, 1, 2], z, np.ones_like(z, bool))
        np.testing.assert_array_equal(covered, [True, True, True, False])
        np.testing.assert_array_equal(passed, [True, False, True, False])

    def test_nearest_triangle_and_invalid_reference(self):
        clip = np.array([[-1, -1, .1, 1], [1, -1, .1, 1], [0, 1, .1, 1]])
        front = clip.copy()
        front[:, 2] = .75
        z = np.array([[.6]])
        mask = np.ones_like(z, bool)
        _, passed = depth_hits(np.vstack((front, clip)), np.arange(6), z, mask)
        self.assertTrue(passed[0])
        with self.assertRaises(ValueError):
            depth_hits(clip, [0, 1, 3], z, mask)
        with self.assertRaises(ValueError):
            depth_hits(-clip, [0, 1, 2], z, mask)

    def test_two_instances_preserve_local_coordinates_and_winding(self):
        matrices = np.tile(np.eye(4, 3), (2, 1, 1))
        matrices[1, 3] = [2, 1, -3]
        uv = np.arange(8, dtype="<f4").reshape(4, 2)
        faces = np.array([0, 1, 2, 3, 2, 1], "<u2")
        raw = bytes(160) + uv.tobytes() + faces.tobytes()
        pos, normals, coords, indices, colors = sign_streams(raw, matrices)
        np.testing.assert_array_equal(pos[:4], 0)
        np.testing.assert_array_equal(pos[4:], np.tile([2, 1, -3], (4, 1)))
        np.testing.assert_array_equal(coords, np.tile(uv, (2, 1)))
        np.testing.assert_array_equal(indices, np.r_[faces, faces + 4])
        np.testing.assert_array_equal(normals[:, 2], 1)
        np.testing.assert_array_equal(colors, 1)
        for invalid in (raw[:-1], raw[:-2] + b"\x04\x00"):
            with self.assertRaises(ValueError):
                sign_streams(invalid, matrices)

    def test_base_color_keeps_glb_payload(self):
        doc = b'{"materials":[{"pbrMetallicRoughness":{"baseColorTexture":{"index":2}}}]}'
        doc += b" " * (-len(doc) % 4)
        tail = struct.pack("<I", 4) + b"BIN\0data"
        raw = struct.pack("<4sIII4s", b"glTF", 2, 20 + len(doc) + len(tail), len(doc), b"JSON")
        factor = [.9, .9, .9, 1.]
        result = tint_glb(raw + doc + tail, factor)
        length, size = struct.unpack_from("<II", result, 8)
        self.assertEqual(length, len(result))
        self.assertEqual(size % 4, 0)
        self.assertEqual(result[20 + size:], tail)
        material = json.loads(result[20:20 + size])["materials"][0]["pbrMetallicRoughness"]
        self.assertEqual(material["baseColorFactor"], factor)
        self.assertEqual(material["baseColorTexture"], {"index": 2})

    def test_extractor_requires_new_directory(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "streams"
            capture = Path(root) / "test frame.rdc"
            emit_replay(capture, path)
            compile((path / "extract.py").read_bytes(), "extract.py", "exec")
            with self.assertRaises(FileExistsError):
                emit_replay(capture, path)
