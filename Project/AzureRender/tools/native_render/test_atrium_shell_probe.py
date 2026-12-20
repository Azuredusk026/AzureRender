"""Deterministic material tests on synthetic channels and mirrored UV charts."""
import tempfile
import unittest
from pathlib import Path

import numpy as np

from . import atrium_shell_probe as probe


class ShellProbeTests(unittest.TestCase):
    def setUp(self):
        self.cb = np.zeros((36, 4))
        self.cb[0] = (1, 0, .2, 1)
        self.cb[3, 3] = self.cb[4, 2] = 1
        self.cb[8] = (.7, .6, .5, 1)
        self.cb[22] = (1, 0, 1.5, .25)
        self.cb[23, 2] = self.cb[26, 0] = 1
        self.cb[27, 3] = .95
        self.cb[34] = (0, 0, .2, .75)
        self.color = np.array([[.6, .5, .8, .4]])
        self.packed = np.array([[.5, .5, .5, 1.]])
        self.vertices = np.array([[0., 0, 0], [1., 0, 0], [0, 1., 0]])
        self.normal = np.tile([0., 0, 1], (3, 1))
        self.tris = np.array([[0, 1, 2]])

    def test_unpainted_soffit(self):
        color, rough, metal, n = probe.channels(self.color, self.packed, self.cb)
        np.testing.assert_allclose(color, [[.42, .30, .40]])
        np.testing.assert_allclose([rough, metal], [[.6], [.4]])
        np.testing.assert_allclose(n, [[0, 0, 1]])

    def test_detail_reorientation_and_coverage(self):
        detail = np.array([[.5, .7, .2, .5]])
        mask = np.array([[1., 1., .8, .5]])
        color, rough, metal, n = probe.channels(self.color, self.packed, self.cb, (mask, detail))
        np.testing.assert_allclose(color, [[.168, .12, .28]])
        np.testing.assert_allclose([rough, metal], [[.77], [.16]])
        expected = np.array([[0., -.6, np.sqrt(.84)]])
        np.testing.assert_allclose(n, expected/np.linalg.norm(expected))
        self.assertEqual(self.color[0, 3], .4)

    def test_deadband_and_roughness_failure(self):
        self.packed[0, :2] = [.505, .495]
        np.testing.assert_allclose(probe.unpack(self.packed), [[0., 0., 1.]])
        self.cb[33, 3] = .3
        with self.assertRaises(ValueError):
            probe.channels(self.color, self.packed, self.cb, (self.color, self.packed))

    def test_hdr_strip_uses_alpha(self):
        cb = self.cb[:27].copy()
        cb[26, 1] = 3
        cb[22, 1] = 1
        cb[24] = [16., 10., 8., 1.]
        light = np.tile(self.packed, (4, 1))
        light[:, 3] = [0., .05, .5, 1.]
        np.testing.assert_allclose(probe.strip_emission(light, cb),
                                   [[0., 0., 0.], [0., 0., 0.], [8., 5., 4.], [16., 10., 8.]])
        with self.assertRaises(ValueError):
            probe.strip_emission(light, self.cb)

    def test_handedness_and_degenerate_chart(self):
        for sign in [1, -1, 0]:
            uv = self.vertices[:, :2]*[1, sign]
            tangent = probe.preserve_basis(self.vertices, self.normal, uv, self.tris)
            np.testing.assert_allclose(tangent, np.tile([1, 0, 0, sign or 1], (3, 1)))
        with self.assertRaises(ValueError):
            probe.preserve_basis(self.vertices, self.normal, uv, np.array([[0, 1, 3]]))

    def test_unexpected_replay(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root/"receipt.json").write_text('{"status":"failed","frame":3534}')
            with self.assertRaises(ValueError):
                probe.inspect(root, 44)


if __name__ == "__main__":
    unittest.main()
