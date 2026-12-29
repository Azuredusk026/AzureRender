import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest

import numpy as np

from measure_material_visibility import measure


class VisibleMaterialTests(unittest.TestCase):
    def test_depth_label_draw_control_and_crop(self):
        ref = np.zeros((2, 3, 3), dtype=np.uint8)
        base = ref.copy()
        base[:, :, 0] = [[6, 12, 18], [24, 30, 36]]
        hidden = base.copy()
        hidden[:, 1:] = 0
        labels = np.array([[1, 1, 2], [1, 1, 1]], dtype=np.uint8)
        result = measure(ref, base, hidden, ref, labels, 1, (0, 0, 3, 1))
        self.assertEqual(result, {'depthPixels': 2, 'confirmedPixels': 1,
                                  'baselineMAD': 4, 'candidateMAD': 0, 'changedPixels': 1})
        empty = measure(ref, base, base, ref, labels, 1, (0, 0, 3, 2))
        self.assertIsNone(empty['candidateMAD'])
        with self.assertRaises(ValueError):
            measure(ref, base, hidden, ref, labels, 1, (0, 0, 4, 2))


if __name__ == '__main__':
    unittest.main()
