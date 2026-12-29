import engine_paths  # Shared tool imports for direct runs and discovery.
from pathlib import Path
import tempfile
import unittest

import numpy as np
from PIL import Image

from cli.assets.bake_albedo_detail import bake


class AlbedoDetailTests(unittest.TestCase):
    def test_periodic_area_average_in_linear_light_and_base_alpha(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            base = root / 'base.png'
            detail = root / 'detail.png'
            output = root / 'result.png'
            Image.new('RGBA', (3, 1), (0, 0, 0, 63)).save(base)
            pixels = np.array([[(255, 255, 255, 255), (255, 0, 0, 0)]], dtype=np.uint8)
            Image.fromarray(pixels).save(detail)
            bake(base, detail, output, (3, 1), 1)
            with Image.open(output) as image:
                self.assertEqual(np.asarray(image)[0].tolist(), [[188, 188, 188, 63]] * 3)
            with self.assertRaises(ValueError):
                bake(base, detail, output, (1, 1), 1)

    def test_periodic_bilinear_magnification(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            base, detail, output = (root / name for name in ['base.png', 'detail.png', 'out.png'])
            Image.new('RGB', (4, 1)).save(base)
            Image.fromarray(np.array([[[0, 0, 0], [255, 255, 255]]], dtype=np.uint8)).save(detail)
            bake(base, detail, output, (1, 1), 1)
            with Image.open(output) as image:
                self.assertEqual(np.asarray(image)[0, :, 0].tolist(), [137, 137, 225, 225])


if __name__ == '__main__':
    unittest.main()
