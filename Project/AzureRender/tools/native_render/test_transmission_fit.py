"""Independent linear-light fixtures for the transmission estimator."""
import unittest

import numpy as np

from native_render.transmission_fit import fit_transmission


class TransmissionTests(unittest.TestCase):
    def fit(self, a, b, y, **kwargs):
        return fit_transmission([a], [b], [y], (0.25, 0.75), min_response=0.01, **kwargs)

    def test_recovers_setting_with_unrelated_pixels_and_one_bright_outlier(self):
        fit = self.fit([1, 2, 3, 0, 0, 2], [3, 6, 9, 500, 0.001, 1],
                       [1.5, 3, 4.5, 3000, 5, 1])
        self.assertAlmostEqual(fit.setting, 0.375)
        self.assertEqual(fit.samples, 4)
        self.assertLess(fit.predicted_error, fit.low_error)

    def test_spatial_holdout_and_exposure_invariance(self):
        low = np.arange(12).reshape(3, 4)
        high = low + 4
        mask = low % 2 == 0
        target = np.where(mask, low + 3, np.nan)
        for exposure in (0.125, 4):
            fit = fit_transmission(low * exposure, high * exposure, target * exposure,
                                   (0, 1), min_response=0.1, mask=mask)
            self.assertAlmostEqual(fit.setting, 0.75)
            self.assertEqual(fit.samples, 6)
            self.assertAlmostEqual(fit.predicted_error, 0)

    def test_no_extrapolation(self):
        self.assertEqual(self.fit([1], [2], [3]).setting, 0.75)
        self.assertEqual(self.fit([1], [2], [0]).setting, 0.25)

    def test_invalid_input(self):
        for kwargs in (dict(settings=(1, 1)), dict(min_response=0),
                       dict(mask=[True]), dict(mask=[[1]]), dict(mask=[[False]]),
                       dict(low=[[-1]]), dict(target=[[np.inf]]), dict(high=[[0]]),
                       dict(target=[[0, 1]])):
            params = dict(low=[[0]], high=[[1]], target=[[1]], settings=(0, 1),
                          min_response=0.01)
            with self.subTest(kwargs=kwargs), self.assertRaises(ValueError):
                fit_transmission(**(params | kwargs))


if __name__ == "__main__":
    unittest.main()
