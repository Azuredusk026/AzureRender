"""Texture-free sidecars must retain the exact ordered collision triangle stream."""
import copy
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

import numpy as np

from .atrium_collision_payload import derive, geometry_glb, triangle_stream
from .atrium_lighting_profile import digest
from .atrium_surface_layers import pack, read_glb


def quad():
    positions = np.array([[0, -0., 0], [0, 1, 0], [-2, 1, 0], [-2, 0, 0]], "<f4")
    indices = np.array([1, 2, 3, 3, 0, 1], "<u2")
    draws = [dict(attributes=dict(POSITION=0), indices=i) for i in [1, 2]]
    views = [dict(buffer=0, byteLength=48), dict(buffer=0, byteOffset=48, byteLength=12)]
    data = [dict(bufferView=0, componentType=5126, count=4, type="VEC3")]
    data += [dict(bufferView=1, componentType=5123, count=3, type="SCALAR",
                  byteOffset=i) for i in (0, 6)]
    doc = dict(asset=dict(version="2.0"), scene=0, scenes=[dict(nodes=[0])], nodes=[dict(mesh=0)],
               images=[dict(uri="ignored.png")], meshes=[dict(primitives=draws)],
               bufferViews=views, accessors=data, buffers=[dict(byteLength=60)])
    return doc, positions.tobytes() + indices.tobytes(), positions[indices].tobytes()


def source_files(root, name):
    doc, data, _ = quad()
    original = root / (name+".glb")
    original.write_bytes(pack(doc, data))
    meta = root / (name+".glb.azmeta")
    meta.write_text(json.dumps(dict(id=name)), encoding="utf8")
    return {"project/assets/"+p.name: (p, digest(p)) for p in (original, meta)}


def scene():
    bodies = [dict(shape="mesh", mesh=name) for name in ["full", "same", "full"]]
    bodies.append(dict(shape="box"))
    return dict(nodes=[dict(components={"azure.rigid-body": dict(data=entry)}) for entry in bodies],
                resources=[dict(asset="same"), dict(asset="full")])


class CollisionPayloadTests(unittest.TestCase):
    def test_two_draws_preserve_order_and_signed_zero(self):
        doc, data, expected = quad()
        self.assertEqual(triangle_stream(doc, data), expected)
        doc["meshes"][0]["primitives"].reverse()
        self.assertEqual(triangle_stream(doc, data), expected[36:]+expected[:36])

    def test_index_width_and_large_input(self):
        with TemporaryDirectory() as tmp:
            src = Path(tmp) / "mesh.glb"
            for repeats, component in [(1, 5123), (11000, 5125)]:
                stream = quad()[2] * repeats
                src.write_bytes(geometry_glb(stream))
                doc, parts = read_glb(src)
                binary, = [v for k, v in parts if k == 0x004E4942]
                self.assertNotIn("images", doc)
                self.assertNotIn("materials", doc)
                self.assertEqual(doc["accessors"][1]["componentType"], component)
                self.assertEqual(triangle_stream(doc, binary), stream)

    def test_deformed_or_transformed_input_is_rejected(self):
        for mutate in (lambda d: d.update(animations=[{}]),
                       lambda d: d.update(extensionsUsed=["EXT_meshopt_compression"]),
                       lambda d: d["nodes"][0].update(scale=[2, 1, 1]),
                       lambda d: d["meshes"][0]["primitives"][0].update(targets=[{}]),
                       lambda d: d["meshes"][0]["primitives"][0].update(mode=1),
                       lambda d: d["meshes"][0]["primitives"][0]["attributes"].update(JOINTS_0=0)):
            doc, data, _ = quad()
            mutate(doc)
            with self.assertRaises(ValueError):
                triangle_stream(doc, data)

    def test_invalid_geometry_is_rejected(self):
        doc, data, _ = quad()
        with self.assertRaises(ValueError):
            triangle_stream(doc, data[:-2]+b"\xff\xff")
        with self.assertRaises(ValueError):
            triangle_stream(doc, np.float32(np.nan).tobytes()+data[4:])
        doc["bufferViews"][1]["byteLength"] = 24
        with self.assertRaises(ValueError):
            triangle_stream(doc, data)
        for stream in [b"", bytes(35), bytes(32)+np.float32(np.inf).tobytes()]:
            with self.assertRaises(ValueError):
                geometry_glb(stream)

    def test_only_collision_mesh_references_change(self):
        with TemporaryDirectory() as tmp:
            inv = source_files(Path(tmp), "full") | source_files(Path(tmp), "same")
            level = scene()
            original = copy.deepcopy(level)
            revised, files, audit = derive(level, inv)
            self.assertEqual(level, original)
            self.assertEqual(len(files), 2)
            self.assertEqual(audit["full"]["asset"], audit["same"]["asset"])
            self.assertEqual(audit["full"]["bodies"], 2)
            self.assertEqual(audit["full"]["triangleDigest"], hashlib.sha256(quad()[2]).hexdigest())
            for node in original["nodes"][:3]:
                node["components"]["azure.rigid-body"]["data"]["mesh"] = audit["same"]["asset"]
            self.assertEqual(revised, original)
            self.assertEqual(derive(level, inv), (revised, files, audit))
            path = inv["project/assets/same.glb"][0]
            path.write_bytes(b"changed")
            with self.assertRaises(ValueError):
                derive(level, inv)

    def test_geometry_only_asset_is_left_untouched(self):
        with TemporaryDirectory() as tmp:
            inv = source_files(Path(tmp), "full")
            path = inv["project/assets/full.glb"][0]
            path.write_bytes(geometry_glb(quad()[2]))
            inv["project/assets/full.glb"] = (path, digest(path))
            self.assertEqual(derive(scene(), inv), (scene(), {}, {}))
