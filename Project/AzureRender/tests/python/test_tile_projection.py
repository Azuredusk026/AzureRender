import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest

import numpy as np
from tile_projection import tile_projection


class TileProjectionTests(unittest.TestCase):
    def test_each_pixel_center_maps_back_to_the_parent_view(self):
        projection = np.array([[2, 0, .1, 0], [0, 3, -.2, 0],
                               [0, 0, .8, .1], [0, 0, 1, 0]], dtype=float)
        for y in range(4):
            for x in range(4):
                local = tile_projection(projection, x, y, 4)
                for u, v in ((.5, .5), (.15625, .84375)):
                    ndc = np.array([2 * ((x + u) / 4) - 1, 1 - 2 * ((y + v) / 4), .6, 1])
                    point = np.linalg.solve(projection, ndc)
                    actual = local @ point
                    np.testing.assert_allclose(actual, [2 * u - 1, 1 - 2 * v, .6, 1], atol=1e-12)

    def test_full_view_and_invalid_coordinates(self):
        source = np.eye(4)
        np.testing.assert_array_equal(tile_projection(source, 0, 0, 1), source)
        for x, y, n in ((-1, 0, 2), (0, 2, 2), (0, 0, 0), (True, 0, 1)):
            with self.assertRaises(ValueError):
                tile_projection(source, x, y, n)
        with self.assertRaises(ValueError):
            tile_projection(np.full((4, 4), np.nan), 0, 0, 1)


if __name__ == "__main__":
    unittest.main()
