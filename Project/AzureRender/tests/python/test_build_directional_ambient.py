import engine_paths  # Shared tool imports for direct runs and discovery.
import math
from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from cli.assets.build_directional_ambient import convert, project


def volume(cells):
    header = struct.pack('<8s4f3I', b'AZIV0002', -2, 0, 3, 1, len(cells), 1, 1)
    return header + np.asarray(cells, dtype='<f4').tobytes()


class DirectionalAmbientTests(unittest.TestCase):
    def test_limits_and_independent_cells(self):
        source = np.zeros((2, 32))
        source[0, [0, 8, 16]] = 0.75
        source[0, [3, 11, 19]] = 0.6
        source[1, [3, 11, 19]] = 0.2
        source[:, 27] = [0.5, 0]
        data = volume(source)
        packed = project(data, [1, 0, 0], [0.2, 0.2, 0.2], 1)
        self.assertEqual(packed[:8], b'AZIV0001')
        self.assertEqual(packed[8:36], data[8:36])
        rows = np.frombuffer(packed[36:], dtype='<f4').reshape(2, 16)
        light = rows[0, :12].reshape(3, 4)
        np.testing.assert_allclose(light[:, 3] + light[:, 0], 0.8, atol=1e-6)
        np.testing.assert_allclose(light[:, 3] - light[:, 0], 0.1, atol=1e-6)
        np.testing.assert_allclose(rows[1, [3,7,11]], 0.2)
        np.testing.assert_array_equal(rows[:, 12], [0.5, 0])
        self.assertTrue((rows[:, 13:] == 0).all())

    def test_mix_bright_endpoint_after_limits(self):
        row = np.zeros(32)
        row[[3, 11, 19]] = [1.4, .1, -.6]
        row[27] = 1
        packed = project(volume([row]), [1, 0, 0], [.2, .2, .2], .8,
                         bright_to_white=.25)
        light = np.frombuffer(packed[36:], dtype='<f4')[:12].reshape(3, 4)
        np.testing.assert_allclose(light[:, 3] + light[:, 0] + .2,
                                   [.85, .475, .25], atol=1e-6)
        np.testing.assert_allclose(light[:, 3] - light[:, 0], [1, .1, 0], atol=1e-6)
        for fraction in [-.1, 1.1, math.nan]:
            with self.assertRaises(ValueError):
                project(volume([row]), [1, 0, 0], [0, 0, 0], 1, bright_to_white=fraction)

    def test_bad_grid_and_light(self):
        row = np.zeros(32)
        for index, value in [(27, -0.1), (27, 1.1), (28, 1)]:
            cell = row.copy()
            cell[index] = value
            with self.subTest(index=index, value=value), self.assertRaises(ValueError):
                project(volume([cell]), [0, 1, 0], [1, 1, 1], 1)
        for direction, rgb, ceiling in [([0, 0, 0], [1, 1, 1], 1),
                                        ([0, 1, 0], [-1, 0, 0], 1),
                                        ([0, 1, 0], [1, 1, 1], math.nan)]:
            with self.assertRaises(ValueError):
                project(volume([row]), direction, rgb, ceiling)

    def test_zero_axis_and_input_protection(self):
        row = np.zeros(32)
        row[[3, 11, 19, 27]] = [0.3, 0.4, 0.5, 1]
        data = volume([row])
        with tempfile.TemporaryDirectory() as directory:
            source = Path(directory) / 'source.aziv'
            out = Path(directory) / 'out.aziv'
            source.write_bytes(data)
            convert(source, out, [0,1,0], [0,0,0], None)
            coeff = np.frombuffer(out.read_bytes()[36:], dtype='<f4')[:12].reshape(3,4)
            np.testing.assert_array_equal(coeff[:, :3], 0)
            np.testing.assert_allclose(coeff[:, 3], [0.3,0.4,0.5])
            with self.assertRaises(ValueError):
                convert(source, source, [0,1,0], [0,0,0], None)
            with self.assertRaises(ValueError):
                convert(source, out, [0,1,0], [0,0,0], None)
            self.assertEqual(source.read_bytes(), data)
        for broken in [data[:-1], data[1:], data[:36] + struct.pack('<f', math.nan) + data[40:]]:
            with self.assertRaises(ValueError):
                project(broken, [1,0,0], [1,1,1], 1)


if __name__ == '__main__':
    unittest.main()
