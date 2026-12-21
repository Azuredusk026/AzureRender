"""Verify that floor recovery changes only the authored color and coverage image."""
from copy import deepcopy
import io
import json
import struct
import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np
from PIL import Image

from . import atrium_floor_marks as marks


class FloorMarksTests(unittest.TestCase):
    def setUp(self):
        self.view = np.zeros((27, 4), "<f4")
        self.view[26, 0] = -1
        self.material = np.zeros((23, 4), "<f4")
        self.material[8] = 1
        self.material[11:13, :2] = 1
        self.material[22, 0] = .731
        self.cutoff = float(self.material[22, 0])
        self.doc = dict(materials=[dict(name="M_mdecal_com_zmdpenicon+1_001_04", alphaMode="MASK",
                                        alphaCutoff=self.cutoff, doubleSided=True,
                                        pbrMetallicRoughness=dict(baseColorTexture=dict(index=2)))],
                        textures=[dict(sampler=0, source=i) for i in range(4)],
                        samplers=[dict(magFilter=9729, minFilter=9987)],
                        images=[dict(bufferView=i) for i in range(4)], bufferViews=[{}] * 4)
        self.pixels = np.broadcast_to(np.array([17, 32, 63, 128], dtype=np.uint8), (2048, 2048, 4))

    def test_native_parameters(self):
        self.assertEqual(marks.binding(self.view, self.material), (-1, self.cutoff))
        for row, lane in [(8, 1), (11, 1), (12, 3), (22, 0)]:
            other = self.material.copy()
            other[row, lane] += .01
            with self.assertRaises(ValueError):
                marks.binding(self.view, other)
        self.view[26, 0] = 0
        with self.assertRaises(ValueError):
            marks.binding(self.view, self.material)

    def test_wrong_program_or_size(self):
        for patch_data in (dict(binary="changed"), dict(resources={"0": ["16716", "BC7_SRGB", 1024, 1024, 11]})):
            ps = dict(binary=marks.PROGRAM, resources={"0": ["16716", "BC7_SRGB", 2048, 2048, 12]})
            ps.update(patch_data)
            trace = dict(frame=3534, status="passed", events={"7639": dict(stages={"7639-ps": ps})})
            with patch.object(marks, "read", return_value=trace), self.assertRaises(ValueError):
                marks.inspect(Path("."), Path("."))

    def test_binding_and_threshold_are_mandatory(self):
        for change in (dict(alphaMode="BLEND"), dict(alphaCutoff=.5), dict(doubleSided=False)):
            doc = deepcopy(self.doc)
            doc["materials"][0].update(change)
            with self.assertRaises(ValueError):
                marks.updated(doc, b"", self.pixels, self.cutoff)
        self.doc["textures"][2]["source"] = 0
        with self.assertRaises(ValueError):
            marks.updated(self.doc, b"", self.pixels, self.cutoff)

    def test_incomplete_or_resized_rgba(self):
        for bad in (self.pixels[..., :3], self.pixels[::2, ::2], self.pixels.view(np.int8)):
            with self.assertRaises(ValueError):
                marks.updated(self.doc, b"", bad, self.cutoff)

    def test_rebind_preserves_other_tables_and_alpha(self):
        keep = deepcopy(self.doc)
        encoded = marks.updated(self.doc, b"abc", self.pixels, self.cutoff)
        self.assertEqual(self.doc, keep)
        n, = struct.unpack_from("<I", encoded, 12)
        doc = json.loads(encoded[20:20+n])
        for key in ("textures", "samplers", "materials"):
            self.assertEqual(doc[key], self.doc[key])
        for i in (0, 1, 3):
            self.assertEqual(doc["images"][i], self.doc["images"][i])
        view = doc["bufferViews"][doc["images"][2]["bufferView"]]
        self.assertEqual(view["byteOffset"], 4)
        binary = encoded[n+28:]
        self.assertEqual(binary[:4], b"abc\0")
        with Image.open(io.BytesIO(binary[4:4+view["byteLength"]])) as image:
            self.assertEqual(image.size, (2048, 2048))
            self.assertEqual(image.getpixel((1023, 1024)), (17, 32, 63, 128))
