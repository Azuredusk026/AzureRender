import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np

from . import atrium_bloom_profile as bloom


class BloomProfileTests(unittest.TestCase):
    def setUp(self):
        self.knee = np.array([1., .49999, 1.00002, .25 / .50001])
        self.color = np.ones(4)
        self.blend = np.array([.35, 0., 1., 0.])
        self.weights = np.tile([.41, 0., 0., 0.], (8, 1))

    def controls(self):
        return bloom.configuration(self.knee, self.color, self.blend, self.weights)

    def test_threshold_and_bounded_levels(self):
        self.assertEqual(self.controls(), dict(levels=6, threshold=1., spread=.41, strength=.35))

    def test_rejected_extraction_or_reconstruction_controls(self):
        for field, index, value in [(self.knee, 1, 0), (self.knee, 3, np.inf), (self.blend, 2, .5),
                                    (self.color, 2, 0), (self.weights, (4, 0), .42),
                                    (self.weights, (0, 1), 1), (self.blend, 0, 1.01)]:
            with self.subTest(index=index, value=value):
                saved = field.copy()
                field[index] = value
                with self.assertRaises(ValueError):
                    self.controls()
                field[:] = saved

    def test_hue_and_knee(self):
        values = np.array([[0., 0., 0.], [.25, .25, 0.], [1., .5, .25], [4., 2., 1.]])
        expected = np.array([[0., 0., 0.], [0., 0., 0.], [.125, .0625, .03125], [3., 1.5, .75]])
        np.testing.assert_allclose(bloom.highlight(values, 1.), expected, atol=3e-6)
        np.testing.assert_allclose(bloom.highlight(values, 0.), values)

    def test_uniform_field_preserves_energy_with_padding(self):
        source = np.full((14, 38, 3), [1., 2., 3.], np.float32)
        half = bloom.extract(source, 1., True)
        for count in (1, 2, 6):
            for spread in (0., .41, 1.):
                value = bloom.pyramid(half, count, spread, True)
                error = value - bloom.highlight(source[::2, ::2], 1.)
                np.testing.assert_allclose(error, 0., atol=1e-6)

    def test_edge_pulse_and_symmetry(self):
        source = np.zeros((128, 128, 3), np.float32)
        source[63:65, 63:65, 0] = 4.
        first = bloom.extract(source, 1., True)
        wide = bloom.pyramid(first, 4, .41, True)
        np.testing.assert_allclose(wide, wide[::-1], atol=1e-7)
        np.testing.assert_allclose(wide, wide[:, ::-1], atol=1e-7)
        self.assertEqual(wide[..., 1:].max(), 0.)
        self.assertGreater(wide[12, 32, 0], 0.)
        source[-1, -1, :] = 8.
        self.assertGreater(bloom.extract(source, 1., True)[-1, -1, 0], 0.)

    def test_invalid_samples_and_parameters_fail(self):
        for source in (np.ones((1, 3, 3)), np.full((2, 2, 3), np.nan), np.ones((4, 4, 4))):
            with self.assertRaises(ValueError):
                bloom.extract(source, 1., True)
        for levels, spread in ((7, .41), (0, 0.), (3, np.nan), (3, 1.01)):
            with self.assertRaises(ValueError):
                bloom.pyramid(np.zeros((2, 2, 3)), levels, spread, True)

    def test_scene_isolated_and_not_applied_twice(self):
        scene = {"renderSettings": {"bloomEnabled": True, "bloomStrength": .095,
                                     "bloomThreshold": 1.05, "gradeLut": {"inputFilter": {}}}}
        with patch.object(bloom, "inspect", return_value=self.controls()):
            upgraded, settings = bloom.apply(scene, None)
            self.assertEqual(scene["renderSettings"]["bloomStrength"], .095)
            self.assertEqual(upgraded["renderSettings"]["bloomStrength"], .35)
            self.assertTrue(settings["render.bloomScattering"])
            self.assertEqual(settings["render.bloomPyramidLevels"], 6)
            with self.assertRaises(ValueError):
                bloom.apply(upgraded, None)

    def test_changed_receipt_fails_before_access(self):
        with tempfile.TemporaryDirectory() as root:
            Path(root, "receipt.json").write_text("{}", encoding="utf8")
            with self.assertRaises(ValueError):
                bloom.inspect(root)


if __name__ == "__main__":
    unittest.main()
