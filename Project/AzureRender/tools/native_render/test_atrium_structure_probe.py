"""Synthetic coverage of coordinate and file contracts for opaque local geometry."""
import hashlib
import io
import json
import struct
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np
from PIL import Image

from .atrium_gallery_probe import charts
from .atrium_structure_probe import attach, convert, data, encode, verify_projection


class StructureTests(unittest.TestCase):
    def setUp(self):
        self.p = np.array([[0., 0, 1], [1., 0, 1], [0, 1., 1], [1., 1., 1]])
        self.faces = np.array([[0, 1, 2], [1, 3, 2]], dtype=np.uint16)
        self.post = np.zeros((4, 26))
        self.post[:, :3] = self.p
        self.post[:, 3] = 1.
        self.post[:, 10] = 1
        self.post[:, 11] = self.post[:, 14] = 1.

    def test_handedness_and_domain(self):
        (xyz, normal, tangent, tex, tri), cos = convert(self.p, self.post, self.p, self.faces)
        self.assertAlmostEqual(cos, 1.)
        np.testing.assert_equal(xyz, self.p*[-1, 1, 1])
        np.testing.assert_equal(tex, self.p[:, :2]*[1, -1])
        np.testing.assert_equal(tangent[:, 3], np.ones(4))
        np.testing.assert_equal(tangent[:, 0], -np.ones(4))
        np.testing.assert_equal(normal[:, 2], np.ones(4))
        np.testing.assert_equal(tri, self.faces[:, [0, 2, 1]])
        with self.assertRaises(ValueError):
            convert(self.p, self.post, self.p, tri)
        self.post[0, 14] = -1
        with self.assertRaises(ValueError):
            convert(self.p, self.post, self.p, self.faces)

    def test_projection_rejects_stale_instance_and_unjittered_position(self):
        camera = np.zeros((45, 4))
        camera[32:36] = np.eye(4)
        jitter = np.zeros((20, 4))
        self.assertEqual(verify_projection(self.p, self.post, camera, jitter), 0.)
        jitter[19, 2] = 1.e-4
        with self.assertRaises(ValueError):
            verify_projection(self.p, self.post, camera, jitter)
        self.post[:, 0] -= .0002
        self.assertLess(verify_projection(self.p, self.post, camera, jitter), 1.e-8)
        camera[44, 2] = .01
        with self.assertRaises(ValueError):
            verify_projection(self.p, self.post, camera, jitter)

    def test_chart_preserves_orientation_lengths_and_padding(self):
        faces, texels, corners, sizes, extent = charts(self.p, self.faces, 15, 4, 32)
        self.assertEqual(extent[0], 32)
        self.assertEqual(extent[1] % 32, 0)
        for prior, current in zip(self.faces, faces, strict=True):
            self.assertTrue(any(np.array_equal(np.roll(prior, k), current) for k in range(3)))
        self.assertGreaterEqual(np.min(texels-corners[:, None]), 4-1.e-6)
        self.assertGreaterEqual(np.min((corners+sizes)[:, None]-texels), 4-1.e-6)
        self.assertTrue(np.any(corners[1] >= corners[0]+sizes[0]))
        world = self.p[faces]
        np.testing.assert_allclose(np.linalg.norm(texels-np.roll(texels, 1, 1), axis=2),
                                   15*np.linalg.norm(world-np.roll(world, 1, 1), axis=2))
        for bad in (np.array([[0, 1, 0]]), np.array([[0, 1, 4]]), np.array([[-1, 1, 2]])):
            with self.assertRaises(ValueError):
                charts(self.p, bad)
        with self.assertRaises(ValueError):
            charts(self.p, self.faces, 100, 4, 32)

    def test_scene_binding_does_not_create_colliders_or_mutate_input(self):
        old = dict(nodes=[], resources=[])
        new = attach(old)
        self.assertEqual(old, dict(nodes=[], resources=[]))
        self.assertEqual(set(new["nodes"][0]["components"]), {"azure.transform", "azure.renderable"})
        self.assertEqual(new["nodes"][0]["resourceId"], new["resources"][0]["id"])
        with self.assertRaises(ValueError):
            attach(new)
        with self.assertRaises(ValueError):
            attach(new, "other")

    def test_glb_streams_and_real_texture_payloads(self):
        values, _ = convert(self.p, self.post, self.p, self.faces)
        maps = [np.full((3, 2, 4), 31*k, np.uint8) for k in range(3)]
        binary = encode(values, maps, "test")
        n = struct.unpack_from("<I", binary, 12)[0]
        gltf = json.loads(binary[20:20+n])
        body = binary[28+n:]
        self.assertEqual(gltf["accessors"][4]["count"], 6)
        self.assertEqual(gltf["accessors"][0]["min"], [-1., 0, 1.])
        self.assertIn("TANGENT", gltf["meshes"][0]["primitives"][0]["attributes"])
        for image, expected in zip(gltf["images"], maps, strict=True):
            view = gltf["bufferViews"][image["bufferView"]]
            start = view["byteOffset"]
            self.assertEqual(start % 4, 0)
            with Image.open(io.BytesIO(body[start:start+view["byteLength"]])) as png:
                np.testing.assert_equal(np.asarray(png), expected)
        with self.assertRaises(ValueError):
            encode((*values[:4], np.array([[0, 1, 4]])), maps, "test")

    def test_digest_size_and_path(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            (root/"mesh").write_bytes(b"abc")
            good = ("mesh", 3, hashlib.sha256(b"abc").hexdigest())
            self.assertEqual(data(root, good, "mesh"), b"abc")
            for case in (("../mesh", 3, good[2]), ("mesh", 4, good[2]), ("mesh", 3, "other")):
                with self.assertRaises(ValueError):
                    data(root, case, "mesh")


if __name__ == "__main__":
    unittest.main()
