import unittest

import numpy as np

from tools.npr_room.local_irradiance import HEADER, local_grid


class IrradianceTests(unittest.TestCase):
    def setUp(self):
        self.cell = np.arange(32, dtype="<f4")/32
        self.cell[27] = 1.
        self.raw = HEADER.pack(b"AZIV0002", -3, -3, -3, 6., 2, 2, 2)+self.cell.tobytes()*8
        self.settings = dict(center=[1., 0., -1.], radius=2., color=[.5, .25, 0],
                             origin=[-2, -2, -3], shape=[7, 5, 6], step=1.)

    def test_world_space_and_direction_preservation(self):
        result = local_grid(self.raw, **self.settings)
        grid = np.frombuffer(result, dtype="<f4", offset=HEADER.size).reshape(6, 5, 7, 32)
        delta = grid-self.cell
        np.testing.assert_array_equal(delta[2, 2, 3, [3, 11, 19]], [.5, .25, 0])
        self.assertEqual(delta[2, 1, 3, 3], .5*(1-.25)**2)
        self.assertEqual(delta[4, 2, 3, 3], 0)
        self.assertTrue((np.delete(delta, [3, 11, 19], axis=3) == 0).all())

    def test_rejects_clipping_invalid_energy_and_excessive_size(self):
        for change in (dict(radius=3), dict(step=0), dict(color=[-1, 1, 1]),
                       dict(shape=[500]*3), dict(center=[0, float("nan"), 1])):
            with self.assertRaises(ValueError):
                local_grid(self.raw, **(self.settings | change))

    def test_preserves_nonuniform_input_by_refusing_replacement(self):
        for source in (b"", self.raw[:-1], self.raw[:-4]+bytes(4)):
            with self.assertRaises(ValueError):
                local_grid(source, **self.settings)
