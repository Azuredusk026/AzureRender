import tempfile
import unittest
from pathlib import Path

import numpy as np

from .atrium_surface_audit import bake, bilinear, checked_path, orientation, tangent_samples


class SurfaceAuditTests(unittest.TestCase):
    def test_repeat_centres_and_wrap(self):
        row = np.array([[[1, 2, 3], [5, 6, 7]]], dtype=float)
        result = bilinear(row, [[.25, .5], [.75, 0], [-.25, 3], [1., .5]])
        np.testing.assert_allclose(result, [[1, 2, 3], [5, 6, 7], [5, 6, 7], [3, 4, 5]])
        with self.assertRaises(ValueError):
            bilinear(row, [[float("nan"), 0.]])

    def test_holdout_must_independently_support_the_change(self):
        y, x = np.indices((8, 64)).reshape(2, -1)
        v = np.stack([(y - 4.) * .05, (x % 11 - 5.) * .14, np.ones_like(x)], axis=1)
        observation = v * [1, -1, 1]
        result = orientation(observation, v, x, y)
        self.assertTrue(result["supported"])
        self.assertEqual(result["discovery"]["samples"], result["validation"]["samples"])
        observation[x >= 32] = v[x >= 32]
        result = orientation(observation, v, x, y)
        self.assertTrue(result["discovery"]["supported"])
        self.assertFalse(result["validation"]["supported"])
        self.assertFalse(result["supported"])
        self.assertFalse(orientation(v, v, x, y)["supported"])
        self.assertFalse(orientation(-v, v, x, y)["supported"])
        self.assertFalse(orientation(v, v, x % 32, y)["validation"]["supported"])

    def test_trivial_or_confounded_normal_variation_is_not_evidence(self):
        x = np.arange(512)
        y = x * 0
        v = np.tile([.2, .0, 1.], (len(x), 1))
        self.assertFalse(orientation(v, v, x, y)["supported"])
        v[:, 1] = (x % 5 - 2) * .0001
        self.assertFalse(orientation(v * [1, -1, 1], v, x, y)["supported"])
        v[:, 1] *= 1000.
        self.assertFalse(orientation(v * [-1, -1, 1], v, x, y)["supported"])
        with self.assertRaises(ValueError):
            orientation(v, v[:-1], x, y)

    def test_consistent_green_for_nearly_flat_red(self):
        x = np.arange(8192)
        y = x * 0
        v = np.stack([np.full_like(x, .004, dtype=float), (x % 5 - 2) * .05, np.ones_like(x)], axis=1)
        flipped = v * [1, -1, 1]
        self.assertTrue(orientation(flipped, v, x, y, green_only=True)["supported"])
        self.assertFalse(orientation(v, v, x, y, green_only=True)["supported"])
        v[:, 0] = v[:, 1]
        self.assertFalse(orientation(flipped, v, x, y, green_only=True)["supported"])

    def test_edges_overlaps_and_invalid_frames_do_not_vote(self):
        owned = np.ones((10, 12), dtype=bool)
        packed = np.full(owned.shape, 512 | (512 << 10), dtype="<u4")
        row = [3, 4, 0, 1, 0, 1, 0, 0, -1, .25, .33]
        rows = np.array([row, [0, *row[1:]], [6, *row[1:]], [6, *row[1:]], [7, *row[1:]]])
        rows[-1, 5:8] = 0.
        normals, uv, x, y = tangent_samples(rows, owned, packed)
        np.testing.assert_array_equal((x, y), [[3], [4]])
        np.testing.assert_allclose(uv, [[.25, .33]])
        np.testing.assert_allclose(normals, [[0., 0., 1.]], atol=.002)
        with self.assertRaises(ValueError):
            tangent_samples(rows[1:], owned, packed)
        rows[0, 0] = -2
        with self.assertRaises(ValueError):
            tangent_samples(rows, owned, packed)

    def test_guard_local_asset_paths_and_source_digest(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "project").mkdir()
            key = "project/model.glb"
            (root / key).write_bytes(b"changed")
            self.assertEqual(checked_path(root, key), (root / key).resolve())
            for invalid in ("project/../outside.glb", "other/model.glb", "project/index.png"):
                with self.assertRaises(ValueError):
                    checked_path(root, invalid)
            proof = dict(supported=True, discovery=dict(supported=True), validation=dict(supported=False),
                         path=key, source="0" * 64)
            with self.assertRaisesRegex(ValueError, "evidence"):
                bake(root, proof)
            proof["validation"]["supported"] = True
            with self.assertRaisesRegex(ValueError, "changed"):
                bake(root, proof)


if __name__ == "__main__":
    unittest.main()
