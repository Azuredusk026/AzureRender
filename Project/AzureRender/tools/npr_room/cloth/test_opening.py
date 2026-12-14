import unittest

import numpy as np

from tools.npr_room.cloth.opening import boundary, boundary_distances, section


def tube(radius):
    ring = np.array([[-1., -1., 0.], [1., -1., 0.], [1., 1., 0.], [-1., 1., 0.]]) * radius
    low = ring - [0, 0, 1]
    high = ring + [0, 0, 1]
    return np.array([face for i in range(4)
                     for face in ([low[i-1], low[i], high[i]], [low[i-1], high[i], high[i-1]])])


class SectionTest(unittest.TestCase):
    def setUp(self):
        self.points = np.array([[-1., -1., 0.], [1., -1., 0.], [1., 1., 0.],
                                [1., 1., 0.], [-1., 1., 0.]])
        self.faces = np.array([[0, 1, 2], [0, 3, 4]])
        self.edges = boundary(self.points, self.faces, 0)

    def test_split_seam_and_nearest_body(self):
        self.assertEqual(len(self.edges), 4)
        body = np.concatenate([tube(1.5), tube(2.) + [10, 0, 0]])
        result = section(self.points, self.edges, body)
        self.assertAlmostEqual(result["opening"], 8.)
        self.assertAlmostEqual(result["body"], 12.)
        self.assertEqual(result["span"], 0.)

    def test_open_or_missing_section(self):
        for body in (tube(1.)[:-1], tube(1.) + [0, 0, 5]):
            with self.assertRaises(ValueError):
                section(self.points, self.edges, body)
        with self.assertRaises(ValueError):
            boundary(self.points, self.faces, -1)
        with self.assertRaises(ValueError):
            boundary(self.points, np.tile(self.faces, (2, 1)), 0)

    def test_welded_fan_and_closed_component(self):
        points = np.vstack((self.points, [[0, 0, 0], [0, 0, 0], [5, 0, 0],
                                          [6, 0, 0], [5, 1, 0], [5, 0, 1]]))
        faces = np.array([[0, 1, 5], [1, 2, 5], [3, 4, 6], [4, 0, 6],
                          [7, 8, 9], [7, 8, 10], [7, 9, 10], [8, 9, 10]])
        np.testing.assert_array_equal(boundary_distances(points, faces),
                                      [0, 0, 0, 0, 0, 1, 1, -1, -1, -1, -1])
