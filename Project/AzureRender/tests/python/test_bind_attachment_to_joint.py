import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
from pathlib import Path
import unittest
import numpy as np

from cli.assets.bind_attachment_to_joint import bind, bind_vectors


class BindAttachmentTests(unittest.TestCase):
    def test_bind_positions_and_normal_tangents(self):
        matrix = np.diag([2., 3., 4., 1.])
        matrix[:3, 3] = [1., 2., 3.]
        np.testing.assert_allclose(bind_vectors("POSITION", [[1., 1., 1.]], matrix), [[3., 5., 7.]])
        np.testing.assert_allclose(bind_vectors("NORMAL", [[1., 1., 0.]], matrix), [[3/np.sqrt(13), 2/np.sqrt(13), 0.]])
        np.testing.assert_allclose(bind_vectors("TANGENT", [[0., 0., 1., -1.]], matrix), [[0., 0., 1., -1.]])

    def test_existing_nodes_and_bind_pose_survive_skinning(self):
        positions = np.array([[1., 2., 3.], [0., 1., 0.]], dtype="<f4")
        inverse = np.eye(4, dtype="<f4")
        inverse[0,3] = -3
        payload = inverse.T.tobytes() + positions.tobytes()
        doc = {"nodes": [{"name": "Head", "children": [1]}, {"name": "Pin", "mesh": 0, "translation": [2,0,0]}],
               "buffers": [{"byteLength": len(payload)}], "meshes": [{"primitives": [{"attributes": {"POSITION": 1}}]}],
               "skins": [{"joints": [0], "inverseBindMatrices": 0}], "animations": [], "scenes": [{"nodes": [0]}],
               "bufferViews": [{"buffer": 0, "byteLength": 64}, {"buffer": 0, "byteOffset": 64, "byteLength": 24}],
               "accessors": [{"bufferView": 0, "componentType": 5126, "type": "MAT4", "count": 1},
                             {"bufferView": 1, "componentType": 5126, "type": "VEC3", "count": 2}]}
        snapshot = copy.deepcopy(doc)
        result, data = bind(doc, payload, Path("."), "Pin")
        self.assertEqual(doc, snapshot)
        self.assertEqual(result["nodes"], [{"name": "Head", "mesh": 0, "skin": 0}])
        self.assertEqual(data[:len(payload)], payload)
        attrs = result["meshes"][0]["primitives"][0]["attributes"]
        for key, shape, dtype, expected in (("POSITION", (2,3), "<f4", positions + [5,0,0]),
                                           ("JOINTS_0", (2,4), "<u2", np.zeros((2,4))),
                                           ("WEIGHTS_0", (2,4), "<f4", [[1,0,0,0],[1,0,0,0]])):
            accessor = result["accessors"][attrs[key]]
            offset = result["bufferViews"][accessor["bufferView"]]["byteOffset"]
            np.testing.assert_array_equal(np.ndarray(shape, dtype, data, offset=offset), expected)
        follow = copy.deepcopy(result)
        follow["nodes"][0]["children"] = [1]
        follow["nodes"].append({"name": "Frame", "mesh": 1})
        follow["meshes"].append(copy.deepcopy(snapshot["meshes"][0]))
        stacked, _ = bind(follow, data, Path("."), "Frame")
        head_mesh = stacked["meshes"][stacked["nodes"][0]["mesh"]]
        self.assertEqual(len(stacked["nodes"]), 1)
        self.assertEqual(len(head_mesh["primitives"]), 2)
        self.assertEqual(head_mesh["primitives"][0], result["meshes"][0]["primitives"][0])
        doc["animations"] = [{"channels": [{"target": {"node": 1, "path": "rotation"}}]}]
        with self.assertRaises(ValueError):
            bind(doc, payload, Path("."), "Pin")
