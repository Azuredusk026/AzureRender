"""Test color-wheel preparation, LUT storage and authoring input protection."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import json
from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from cli.assets.build_color_wheel_lut import build_lut, convert, prepare_wheels


def config():
    return dict(schemaVersion=1, lift=[1,1,1,0], gamma=[1,1,1,0], gain=[1,1,1,0],
                toneMapping='clip',dimension=32)


class ColorWheelTests(unittest.TestCase):
    def test_neutral_and_offsets(self):
        cfg=config()
        np.testing.assert_allclose(prepare_wheels(cfg),[[0,0,0],[1,1,1],[1,1,1]],atol=1e-6)
        cfg.update(lift=[1,1,1,.125],gamma=[1,1,1,1],gain=[1,1,1,-.5])
        pixels=build_lut(cfg)
        i=14;v=(10**((i/31-.3860360085964203)/.244160994887352)-.047995999455451965)/5.555555820465088
        self.assertAlmostEqual(float(pixels[i,i*32+i,0]),(.5*v+.125)**.5,places=5)

    def test_lattice_and_boundaries(self):
        cfg=config()
        grid=build_lut(cfg);self.assertEqual(grid.shape,(32,1024,4))
        self.assertTrue((grid[:,:,3]==1).all())
        self.assertEqual(grid[0,31,0],1)
        self.assertEqual(grid[0,31,1],0)
        self.assertEqual(grid[0,31*32,2],1)
        cfg.update(toneMapping='aces-fitted');aces=build_lut(cfg)
        self.assertGreater(aces[14,14*32+14,0],grid[14,14*32+14,0])
        for key,value in [('dimension',1),('toneMapping','unknown'),('gamma',[1,2]),('gain',[1,float('nan'),1,0])]:
            with self.subTest(key=key),self.assertRaises(ValueError):build_lut(dict(cfg,**{key:value}))

    def test_color_boost_before_wheels(self):
        cfg = config()
        neutral = dict(brightness=1, contrast=1, saturation=0)
        np.testing.assert_array_equal(build_lut(cfg), build_lut(dict(cfg, colorBoost=neutral)))
        cfg.update(colorBoost=dict(brightness=0.63, contrast=0.916, saturation=1.2),
                   lift=[1, 1, 1, 0.08])
        grid = build_lut(cfg)
        q = np.array([15, 13, 10])
        rgb = (10 ** ((q / 31 - 0.3860360085964203) / 0.244160994887352)
               - 0.047995999455451965) / 5.555555820465088
        luma = rgb @ [0.299, 0.587, 0.114]
        chroma = 1.2 * (1 - min(1, np.ptp(rgb)))
        boosted = rgb * (1 + chroma * (rgb - luma))
        expected = 0.63 * ((boosted - 0.5) * (1 + (0.916 - 1) / 2.2) + 0.5)
        np.testing.assert_allclose(grid[13, 10 * 32 + 15, :3], expected + 0.08, atol=1e-6)
        for invalid in (None, {}, dict(neutral, brightness=True), dict(neutral, saturation=4)):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                build_lut(dict(cfg, colorBoost=invalid))

    def test_cli_files(self):
        with tempfile.TemporaryDirectory() as tmp:
            src=Path(tmp)/'grade.json';out=Path(tmp)/'grade.azlut';src.write_text(json.dumps(config()))
            convert(src,out)
            raw=out.read_bytes();self.assertEqual(raw[:8],b'AZLUT001')
            size=struct.unpack_from('<I',raw,8)[0];header=json.loads(raw[12:12+size])
            self.assertEqual(header['source']['generator'],'azure.color-wheel-lut')
            self.assertEqual(header['source']['evidence'],1)
            self.assertEqual(len(raw)-12-size,32**3*16)
            with self.assertRaises(ValueError):convert(src,out)
            with self.assertRaises(ValueError):convert(src,src)


if __name__=='__main__':
    unittest.main()
