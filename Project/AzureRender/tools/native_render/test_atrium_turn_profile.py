"""Verify the turn envelope and rejection of unsafe source and trace changes."""
import copy
import math
import tempfile
import unittest
from pathlib import Path

import numpy as np

from .atrium_turn_profile import BASE, PHASE, UPPER, append, chain, compare, controls, derive, frames, modify, opposite
from ..retarget_animation import qmatrix


def rotation(angle, axis=1):
    values = [0., 0., 0., math.cos(math.radians(angle/2))]
    values[axis] = math.sin(math.radians(angle/2))
    return qmatrix(values)


def samples():
    values = np.empty((31, len(UPPER), 3, 3))
    for time in range(31):
        for joint in range(len(UPPER)):
            values[time, joint] = rotation(.2*time) @ rotation(3*joint, 0)
    return values


class TurnTests(unittest.TestCase):
    def test_opposite_uses_model_space(self):
        parent = rotation(61, 2)
        poses = samples()
        mirrored = opposite(parent, [poses[0], poses[30]])
        neutral = current = reflected = parent
        mirror = np.diag([-1., 1., 1.])
        for old, new, other in zip(poses[0], poses[30], mirrored, strict=True):
            neutral = neutral @ old
            current = current @ new
            reflected = reflected @ other
            np.testing.assert_allclose(reflected @ neutral.T, mirror @ current @ neutral.T @ mirror, atol=1.e-10)
            self.assertAlmostEqual(np.linalg.det(other), 1.)

    def test_neutral_and_limits(self):
        poses = samples()
        values = controls(np.eye(3), poses)
        self.assertEqual(values.shape, (5, 91, 4))
        for row in values:
            for i in (0, 60):
                np.testing.assert_array_equal(row[i], [0., 0., 0., 1.])
        np.testing.assert_allclose(qmatrix(values[0, 30]), rotation(-6), atol=1.e-7)
        np.testing.assert_allclose(qmatrix(values[0, -1]), rotation(6), atol=1.e-7)
        poses[30, 0] = rotation(65)
        with self.assertRaisesRegex(ValueError, "envelope"):
            controls(np.eye(3), poses)

    def test_rotation_only(self):
        nodes = list(range(len(BASE)+len(UPPER)))
        doc = dict(buffers=[dict(byteLength=5)], bufferViews=[], accessors=[], animations=[{}]*11)
        result, data = append(doc, b"20261", nodes, controls(np.eye(3), samples()))
        self.assertEqual(len(doc["animations"]), 11)
        self.assertEqual(data[:5], b"20261")
        self.assertTrue(all(v["byteOffset"] % 4 == 0 for v in result["bufferViews"]))
        self.assertEqual(result["buffers"][0]["byteLength"], len(data))
        self.assertEqual([c["target"] for c in result["animations"][-1]["channels"]],
                         [dict(node=n, path="rotation") for n in nodes[len(BASE):]])

    def test_incomplete_hierarchy(self):
        nodes = [dict(name=name, children=[k+1]) for k, name in enumerate(BASE + UPPER)]
        doc = dict(nodes=nodes, scenes=[dict(nodes=[0])])
        self.assertEqual(chain(doc), list(range(len(nodes))))
        nodes[-1]["matrix"] = []
        with self.assertRaises(ValueError):
            chain(doc)
        with self.assertRaises(ValueError):
            frames(dict(animations=[dict(name="another")]*11), b"", list(range(len(nodes))))
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp)/"bad.glb"
            path.write_bytes(b"unknown")
            with self.assertRaisesRegex(ValueError, "character"):
                derive(path, {}, "")

    def test_existing_layer_preserved(self):
        graph = dict(schemaVersion=5, clipLayers=[dict(id="focus", clip=10)], footPlant={})
        old = copy.deepcopy(graph)
        result, script = modify(graph, PHASE)
        self.assertEqual(graph, old)
        self.assertEqual(result["clipLayers"][0], graph["clipLayers"][0])
        layer = result["clipLayers"][1]
        self.assertEqual([p.split("/")[-1] for p in layer["bones"]], UPPER)
        self.assertEqual((layer["clip"], layer["weight"], layer["referenceSeconds"]), (11, .5, 0))
        self.assertIn("math.abs(delta) < 90", script)
        for source in ["", PHASE+PHASE]:
            with self.assertRaises(ValueError):
                modify(graph, source)
        with self.assertRaises(ValueError):
            modify(result, PHASE)

    def test_incomplete_or_moved_trace(self):
        with self.assertRaises(ValueError):
            compare([], [], [], [])
        with self.assertRaisesRegex(ValueError, "outside animation"):
            compare([dict(camera=0)]*780, [dict(camera=1)]*780, [{}]*780, [{}]*780)


if __name__ == "__main__":
    unittest.main()
