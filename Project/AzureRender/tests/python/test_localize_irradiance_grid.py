"""Regression checks for spatially bounded uniform probe fields."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import struct
import unittest

import numpy as np

from cli.assets.localize_irradiance_grid import localize


class LocalProbeTests(unittest.TestCase):
    @staticmethod
    def seed(magic, words, weight):
        cell = np.zeros(words, dtype="<f4")
        cell[3] = 0.33
        cell[weight] = 0.75
        return struct.pack("<8s4f3I", magic, -4, -4, -4, 8, 2, 2, 2) + cell.tobytes() * 8

    def test_keeps_interior_coefficients_and_fades_boundary(self):
        for magic, words, weight in [(b"AZIV0001", 16, 12), (b"AZIV0002", 32, 27)]:
            with self.subTest(magic=magic):
                data = self.seed(magic, words, weight)
                result = localize(data, [0, 0, 0], [0.5, 0.5, 0.5], 0.25)
                self.assertEqual(struct.unpack_from("<8s4f3I", result),
                                 (magic, -.25, -.25, -.25, .25, 5, 5, 5))
                cells = np.frombuffer(result, "<f4", offset=36).reshape(5, 5, 5, words)
                self.assertTrue(np.all(cells[..., 3] == np.float32(.33)))
                expected = np.zeros((5, 5, 5), dtype="<f4")
                expected[1:-1, 1:-1, 1:-1] = .75
                np.testing.assert_array_equal(cells[..., weight], expected)

    def test_rejects_nonuniform_source_and_outside_bounds(self):
        data = self.seed(b"AZIV0002", 32, 27)
        nonuniform = bytearray(data)
        struct.pack_into("<f", nonuniform, 36 + 128, .1)
        for source, upper, step in [(nonuniform, [1, 1, 1], .25), (data, [9, 1, 1], .25),
                                    (data, [1, 1, 1], .0001), (data, [1, 1, 1], 0)]:
            with self.subTest(upper=upper, step=step), self.assertRaises(ValueError):
                localize(source, [0, 0, 0], upper, step)


if __name__ == "__main__":
    unittest.main()
