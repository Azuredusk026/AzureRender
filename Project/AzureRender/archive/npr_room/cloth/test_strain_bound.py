import unittest

import numpy as np

from tools.npr_room.cloth.strain_bound import compare_strain, minimum_strain


class StrainBoundTest(unittest.TestCase):
    def test_rebinding_preserves_source_lengths_and_selection(self):
        ref = np.array([[0., 0., 0.], [2., 0., 0.], [2., 2., 0.]])
        baseline = np.repeat(ref[None], 2, axis=0)
        trial = baseline.copy()
        trial[:, 1, 0] = [3., 1.]
        trial[:, 2, 1] = 9.
        base, changed = compare_strain(ref, [[0, 1]], baseline, trial)
        np.testing.assert_array_equal(base, [[0.], [0.]])
        np.testing.assert_array_equal(changed, [[0.5], [0.5]])
        with self.assertRaises(ValueError):
            compare_strain(ref, [[0, 1]], baseline, trial[1:])

    def test_locked_stretched_compressed_and_reachable(self):
        ref = np.array([[0., 0., 0.], [2., 0., 0.]])
        frames = np.repeat(ref[None], 4, axis=0)
        frames[:, 1, 0] = [3., 4., 0.5, 3.]
        delta = np.zeros_like(frames)
        delta[:, 1, 0] = [0., 1., -0.5, 4.]
        result = minimum_strain(ref, [[0, 1]], frames, delta)
        np.testing.assert_allclose(result[:, 0], [0.5, 0.5, 0.5, 0.])

    def test_bound_for_independent_endpoint_weights(self):
        rng = np.random.default_rng(17)
        ref = rng.normal(size=(12, 3))
        full = rng.normal(size=(31, 12, 3))
        delta = rng.normal(size=full.shape)
        edges = np.column_stack((np.arange(11), np.arange(1, 12)))
        floor = minimum_strain(ref, edges, full, delta)
        rest = np.linalg.norm(np.diff(ref, axis=0), axis=1)
        for _ in range(10):
            trial = full - rng.random(full.shape) * delta
            strain = np.abs(np.linalg.norm(np.diff(trial, axis=1), axis=2) / rest - 1)
            self.assertTrue(np.all(strain + 1.e-12 >= floor))

    def test_invalid_edges_and_missing_pose(self):
        ref = np.eye(3)
        for edges in ([[1, 1]], [[0, -1]], [[3, 1]], [[1., 2.]], []):
            with self.assertRaises(ValueError):
                minimum_strain(ref, edges, ref[None], ref[None])
        with self.assertRaises(ValueError):
            minimum_strain(ref, [[0, 1]], ref[None], ref)
