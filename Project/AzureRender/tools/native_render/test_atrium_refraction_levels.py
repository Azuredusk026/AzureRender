import copy
import json
from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from .atrium_refraction_levels import NAME, SLOTS, bind, chain, check_bindings, convert, header


class RefractionLevelsTests(unittest.TestCase):
    def test_view_and_sampler_are_independent_inputs(self):
        views, samplers = [], []
        for slot, (key, _, _, index) in SLOTS.items():
            views.append(dict(location=dict(slot=slot), descriptor=dict(resource="ResourceId::"+key)))
            info = dict(filter=dict(minify=4, magnify=4, mip=4), maxAnisotropy=8,
                        minLOD=0, maxLOD=1000, addressU=0, addressV=0, mipBias=0.)
            samplers.append(dict(location=dict(slot=index), sampler=info))
        record = dict(stages=dict(PS=dict(bindings=dict(srv=views, sampler=samplers))))
        check_bindings(record)
        for key in ("maxAnisotropy", "mipBias", "minLOD", "maxLOD", "addressV"):
            variant = copy.deepcopy(record)
            variant["stages"]["PS"]["bindings"]["sampler"][0]["sampler"][key] = 3.
            with self.assertRaises(ValueError):
                check_bindings(variant)
        views[-1]["descriptor"]["resource"] = "ResourceId::0"
        with self.assertRaises(ValueError):
            check_bindings(record)

    def test_packed_channels_and_direction(self):
        src = np.array([[[0, 129, 207, 185]], [[127, 128, 255, 0]]], np.uint8)
        self.assertEqual(convert(src, 4).tolist(), src[::-1].tolist())
        self.assertEqual(convert(src, 6)[1, 0].tolist(), [255, 129, 0, 255])
        self.assertEqual(convert(src, 8)[1, 0].tolist(), [0, 126, 207, 185])
        self.assertEqual(convert(src, 5, True)[0, 0].tolist(), [127, 127, 255, 255])
        self.assertEqual(convert(src, 5)[1, 0].tolist(), [0, 129, 128, 255])
        self.assertEqual(src[0, 0, 1], 129)
        with self.assertRaises(ValueError):
            convert(src.astype(np.float32), 8)

    def test_dds_and_incomplete_chain(self):
        blob = header(2048, 0, 12, 28, False)
        self.assertEqual(len(blob), 148)
        self.assertEqual(struct.unpack_from("<4sI", blob), (b"DDS ", 124))
        self.assertEqual(struct.unpack_from("<4I", blob, 12), (2048, 2048, 8192, 0))
        self.assertEqual(struct.unpack_from("<I", blob, 28), (12,))
        self.assertEqual(struct.unpack_from("<5I", blob, 128), (28, 3, 0, 1, 0))
        entry = dict(event=10635, frame=3534, size=[1024, 1024], format="BC7_SRGB", mips=[])
        with self.assertRaises(ValueError):
            chain(Path("."), entry, 4)

    def test_preserves_existing_slots_and_requires_exact_node_count(self):
        scene = dict(resources=[dict(id="object", asset="file")], nodes=[dict(id="pane", resourceId="object")])
        with tempfile.TemporaryDirectory() as root:
            path = Path(root)
            (path/"x.glb.azmeta").write_text(json.dumps(dict(id="file")))
            out, applied = bind(scene, path, {"x.glb": ("glass", 1)})
            self.assertNotIn("materialSlots", scene["nodes"][0])
            self.assertEqual(out["nodes"][0]["materialSlots"], {"name:"+NAME: "glass"})
            self.assertEqual(applied, {"pane": "glass"})
            with self.assertRaises(ValueError):
                bind(scene, path, {"x.glb": ("glass", 2)})
            with self.assertRaises(ValueError):
                bind(out, path, {"x.glb": ("glass", 1)})


if __name__ == "__main__":
    unittest.main()
