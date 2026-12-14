import unittest

import numpy as np

from native_render.atrium_reflection_probe import (
    pack_truncated, stage_delta, unpack_hdr, verify_composite,
)


class ReflectionProbeTests(unittest.TestCase):
    def test_layout_and_subnormals(self):
        white = 960 | (960 << 11) | (480 << 22)
        data = np.array([white, 1, 1 << 22], "<u4")
        result = unpack_hdr(data)
        np.testing.assert_array_equal(result[0], 1)
        self.assertEqual(result[1, 0], 2 ** -20)
        self.assertEqual(result[2, 2], 2 ** -19)
        np.testing.assert_array_equal(pack_truncated(result.astype("<f2")), data)

    def test_binary_selection_and_mutated_outputs(self):
        scene = np.zeros((1, 2), "<u4")
        focus = np.array([[.1, -.1]], "<f2")
        near = np.ones((1, 2, 4), "<f2")
        near[0, 0, 3] = 0
        output = np.array([[0, 960 | (960 << 11) | (480 << 22)]], "<u4")
        result = verify_composite(scene, focus, near, output, output)
        self.assertEqual(result["selected"], 1)
        self.assertEqual(result["mismatches"], 0)
        self.assertEqual(result["copyMismatches"], 0)
        bad = verify_composite(scene, focus, near, scene, output)
        self.assertEqual((bad["mismatches"], bad["copyMismatches"]), (1, 1))
        measured = stage_delta(scene, output)
        self.assertAlmostEqual(measured["meanAbsolute"], .5)

    def test_reject_invalid_inputs_and_other_shader_branches(self):
        scene = np.zeros((1,), "<u4")
        near = np.ones((1, 4), "<f2")
        with self.assertRaises(ValueError):
            verify_composite(scene, np.array([.5]), near, scene, scene)
        near[:, 3] = .5
        with self.assertRaises(ValueError):
            verify_composite(scene, np.array([0]), near, scene, scene)
        with self.assertRaises(ValueError):
            unpack_hdr(np.array([0x7c0], "<u4"))
        with self.assertRaises(ValueError):
            pack_truncated(-np.ones((1, 3), "<f2"))
