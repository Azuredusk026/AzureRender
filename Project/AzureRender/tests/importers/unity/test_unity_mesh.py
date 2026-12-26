"""Exercise serialized mesh storage layouts and Unity's built-in primitives."""
from pathlib import Path
import shutil
import struct
import tempfile
import unittest

import numpy as np

from test_unity_import import HERE, compile_project, read, values
from unity_mesh import vertex_arrays
from test_unity_rigs import write_unity, part
import yaml


class MeshLayoutTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.source = self.root / "source"
        self.assets = self.source / "Assets"
        self.assets.mkdir(parents=True)

    def compile(self):
        output = self.root / "out"
        report = compile_project(self.source, "Assets/Batch.unity", output, strict=True)
        return report, read(output / "assets/scene.azurelevel"), read(output / "assets/mesh-11.gltf")

    def test_half4_padded_normal_and_implicit_rigid_skin(self):
        raw = struct.pack("<3f4e", 1., 2., 3., .6, 0., .8, 0.) + bytes(12) + struct.pack("<I", 7)
        channels = [dict(stream=0, offset=0, format=0, dimension=3),
                    dict(stream=0, offset=12, format=1, dimension=52)]
        channels.extend([dict(dimension=0)] * 11)
        channels.append(dict(stream=1, offset=0, format=10, dimension=1))
        data = {"m_VertexCount": 1, "_typelessdata": raw.hex(), "m_Channels": channels}
        arrays = vertex_arrays({"m_VertexData": data}, self.fail)
        np.testing.assert_allclose(arrays["POSITION"], [[1., 2., -3.]])
        np.testing.assert_allclose(arrays["NORMAL"], [[.6, 0., -.8]], atol=.0003)
        np.testing.assert_allclose(arrays["WEIGHTS_0"], [[1.]])
        np.testing.assert_equal(arrays["JOINTS_0"], [[7]])
        data["_typelessdata"] = raw[:-1].hex()
        with self.assertRaisesRegex(ValueError, "truncated"):
            vertex_arrays({"m_VertexData": data}, self.fail)

    def scene(self, source, **renderer):
        write_unity(self.assets / "Batch.unity",
                    *part(10, "Patch", 0, 33, "MeshFilter", {"m_Mesh": source}, x=8),
                    (23, 13, "MeshRenderer", dict(m_GameObject={"fileID": 10},
                                                 m_Materials=[{"fileID": 0}], **renderer)))

    def test_built_in_quad_and_cube(self):
        for file_id, count in ((10210, 6), (10202, 36)):
            with self.subTest(file_id=file_id):
                self.scene(dict(guid="0000000000000000e000000000000000", fileID=file_id))
                report, _, gltf = self.compile()
                primitive, = gltf["meshes"][0]["primitives"]
                indices = values(gltf, primitive["indices"]).ravel().reshape(-1, 3)
                self.assertEqual(indices.size, count)
                positions = values(gltf, primitive["attributes"]["POSITION"])
                normals = values(gltf, primitive["attributes"]["NORMAL"])
                a, b, c = positions[indices].transpose(1, 0, 2)
                self.assertTrue(np.all(np.sum(np.cross(b-a, c-a)*normals[indices[:, 0]], axis=1) > .99))
                self.assertEqual(report["bindings"][0]["fileID"], str(file_id))
                (self.root / "out").rename(self.root / str(file_id))

    def test_static_batch_uses_owned_indices_and_local_space(self):
        path = HERE / "fixture/Assets/Panel.asset"
        source = yaml.safe_load(path.read_text().split("\n", 3)[3])["Mesh"]
        vertex = source["m_VertexData"]
        raw = np.frombuffer(bytes.fromhex(vertex["_typelessdata"]), "<f4").reshape(3, 10)
        second = raw.copy()
        second[:, 0] += 8
        second[:, 2] += 3
        vertex.update(m_VertexCount=6, _typelessdata=np.vstack([raw, second]).tobytes().hex())
        source["m_SubMeshes"].append(dict(source["m_SubMeshes"][0], firstByte=6, baseVertex=3))
        source["m_IndexBuffer"] *= 2
        write_unity(self.assets / path.name, (43, 4300000, "Mesh", source))
        shutil.copyfile(path.with_suffix(".asset.meta"), self.assets / "Panel.asset.meta")
        self.scene(dict(fileID=4300000, guid="70fb88b7de3f5e128b11128d6f0b201f"),
                   m_StaticBatchInfo=dict(firstSubMesh=1, subMeshCount=1), m_StaticBatchRoot=dict(fileID=0))
        report, level, gltf = self.compile()
        primitive, = gltf["meshes"][0]["primitives"]
        xyz = values(gltf, primitive["attributes"]["POSITION"])
        np.testing.assert_allclose(xyz, raw[:, :3])
        np.testing.assert_equal(values(gltf, primitive["indices"]).ravel(), [0, 1, 2])
        self.assertEqual(level["nodes"][1]["parentId"], "node-11")
        self.assertEqual(report["bindings"][0]["staticBatch"], {"first": 1, "count": 1})
