"""Test color-wheel preparation, LUT storage and authoring input protection."""
import json
from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from build_color_wheel_lut import build_lut, convert, prepare_wheels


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
