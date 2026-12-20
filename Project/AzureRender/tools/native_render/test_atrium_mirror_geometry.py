import unittest

import numpy as np

from .atrium_mirror_geometry import distribution, mirror_matrix


class MirrorGeometryTest(unittest.TestCase):
    def setUp(self):
        self.off = np.zeros((24, 32, 3), np.uint8)
        self.on = self.off.copy()
        self.on[20, 12:16, 0] = [3, 4, 11, 87]
        self.reflected = np.zeros((24, 32), np.uint8)
        self.reflected[20, 15] = 1
        self.direct = np.zeros_like(self.reflected)
        self.direct[2, 2] = 1

    def compare(self, extent=(16, 12)):
        return distribution(self.on, self.off, self.reflected, self.direct, extent)

    def test_nonzero_plane_and_inverse(self):
        transform = mirror_matrix(1.25)
        np.testing.assert_equal(transform @ [2, 3, 4, 1], [2, -.5, 4, 1])
        np.testing.assert_equal(transform @ transform, np.eye(4))
        with self.assertRaises(ValueError):
            mirror_matrix(float("nan"))

    def test_channel_threshold_and_texel_pitch(self):
        groups = self.compare()["thresholds"]
        self.assertEqual(groups["3"]["pixels"], 3)
        self.assertEqual(groups["3"]["onMesh"], 1)
        self.assertEqual(groups["3"]["oneTexel"], 3)
        self.assertEqual(groups["3"]["direct"], 0)
        self.assertEqual(groups["10"]["pixels"], 2)
        self.assertEqual(self.compare((32, 24))["thresholds"]["3"]["oneTexel"], 2)

    def test_empty_or_malformed_mesh(self):
        self.direct[2, 2] = 0
        with self.assertRaises(ValueError):
            self.compare()
        self.direct = self.reflected.T
        with self.assertRaises(ValueError):
            self.compare()

    def test_missing_contrast(self):
        self.on = np.minimum(self.on, 10)
        with self.assertRaises(ValueError):
            self.compare()

    def test_mismatched_images_and_target(self):
        for size in ((0, 2), (16, 25)):
            with self.assertRaises(ValueError):
                self.compare(size)
        self.off = self.off.astype(np.float32)
        with self.assertRaises(ValueError):
            self.compare()


if __name__ == "__main__":
    unittest.main()
