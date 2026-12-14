import json
import struct
import unittest

import numpy as np

from native_render.atrium_canopy_probe import adjust_track, anchor_height


class CanopyProbeTests(unittest.TestCase):
    def test_vertical_correction_preserves_relative_motion(self):
        positions = np.array([[0., 1., 2.], [1., 2., 3.], [3., 6., 4.]])
        bounds = np.array([[0., 0., 0.], [2., 4., 3.]])
        target = bounds + [1., 1.75, 2.]
        shifted, offset = anchor_height([0, 1, 2], positions, .5, bounds, target)
        self.assertAlmostEqual(offset, .25)
        np.testing.assert_array_equal(shifted[:, [0, 2]], positions[:, [0, 2]])
        np.testing.assert_array_equal(np.diff(shifted, axis=0), np.diff(positions, axis=0))

    def test_disallow_extrapolation_duplicate_times_and_nonfinite_bounds(self):
        positions = np.zeros((2, 3))
        bounds = np.array([[0., 0., 0.], [1., 1., 1.]])
        for times, phase in (([0, 1], 2.), ([0, 0], 0.), ([1, 0], .5)):
            with self.assertRaises(ValueError):
                anchor_height(times, positions, phase, bounds, bounds)
        with self.assertRaises(ValueError):
            anchor_height([0, 1], positions, .5, bounds, bounds * np.nan)

    @staticmethod
    def track(visible):
        binary = bytearray()
        views, accessors = [], []
        for data, kind in (([0, 1], "SCALAR"), ([0, 0, 0, 0, 1, 0], "VEC3"),
                           ([visible, visible], "SCALAR"), ([0, 0, 0, 1, 1, 1], "VEC3")):
            raw = np.asarray(data, dtype="<f4").tobytes()
            accessors.append(dict(bufferView=len(views), type=kind, count=2, componentType=5126))
            views.append(dict(buffer=0, byteOffset=len(binary), byteLength=len(raw)))
            binary.extend(raw)
        clip = dict(samplers=[dict(input=0, output=i, interpolation="LINEAR") for i in (1, 2)],
                    channels=[dict(sampler=0, target=dict(node=0, path="translation"))],
                    extensions=dict(AZURE_node_opacity=dict(channels=[dict(node=0, sampler=1)])))
        doc = dict(animations=[clip], nodes=[dict(mesh=0)], bufferViews=views, accessors=accessors,
                   meshes=[dict(primitives=[dict(attributes=dict(POSITION=3))])])
        body = json.dumps(doc).encode()
        body += b" " * (-len(body) % 4)
        header = struct.pack("<4sIII4s", b"glTF", 2, 28 + len(body) + len(binary), len(body), b"JSON")
        return header + body + struct.pack("<I4s", len(binary), b"BIN\0") + binary

    def test_mutations_cannot_silently_reassign_slots(self):
        match = dict(node=0, observedMesh=0, bounds=[[0, 0, 0], [1, 1, 1]])
        raw = self.track(1)
        patched, rows = adjust_track(raw, .5, [match])
        self.assertEqual(rows[0]["dy"], -.5)
        expected = bytearray(raw)
        start = 28 + struct.unpack_from("<I", raw, 12)[0]
        struct.pack_into("<f", expected, start + 12, -.5)
        struct.pack_into("<f", expected, start + 24, .5)
        self.assertEqual(patched, bytes(expected))
        for data, matches in ((self.track(0), [match]), (self.track(np.nan), [match]),
                              (raw, [match, match]), (raw, [dict(match, observedMesh=-1)]),
                              (raw, [dict(match, bounds=[0, 0, 0])]),
                              (raw, [dict(match, bounds=[[0, 0, 0], [1, 2, 1]])])):
            with self.assertRaises(ValueError):
                adjust_track(data, .5, matches)
