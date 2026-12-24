"""从随工程发布的 glTF 核对观测架、系泊环和标板的位置。"""
import base64
import io
import json
from pathlib import Path
import sys
import unittest

import numpy as np
from PIL import Image

PROJECT = Path(__file__).resolve().parents[2] / "projects/OceanCloudsMesh"
sys.path.insert(0, str(PROJECT))
import station


def payload(uri):
    return base64.b64decode(uri.split(",", 1)[1], validate=True)


def decode(name):
    doc = json.loads((PROJECT/"assets"/(name+".gltf")).read_bytes())
    raw = payload(doc["buffers"][0]["uri"])

    def read(i):
        item = doc["accessors"][i]
        view = doc["bufferViews"][item["bufferView"]]
        dtype = {5126: "<f4", 5123: "<u2", 5125: "<u4"}[item["componentType"]]
        data = np.frombuffer(raw, dtype=dtype, offset=view["byteOffset"],
                             count=view["byteLength"]//np.dtype(dtype).itemsize)
        return data.reshape(item["count"], -1)

    parts = {}
    for part in doc["meshes"][0]["primitives"]:
        label = doc["materials"][part["material"]]["name"]
        attrs = {k: read(v) for k, v in part["attributes"].items()}
        parts[label] = attrs, read(part["indices"]).reshape(-1, 3)
    return doc, parts


class StationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.site, cls.parts = decode("station")
        cls.link, cls.steel = decode("chain-link")
        cls.triangles = np.concatenate([a["POSITION"][f] for a, f in cls.parts.values()]).astype(float)
        cls.materials = np.repeat(list(cls.parts), [len(f) for _, f in cls.parts.values()])

    def first_hit(self, origin, direction):
        # 双面求交可同时捕获遮挡、背向光源的几何和误入灯锥的护罩。
        a, b, c = self.triangles.transpose(1, 0, 2)
        edge1, edge2 = b-a, c-a
        n = np.cross(edge1, edge2)
        det = np.sum(n*direction, axis=1)
        t = np.divide(np.sum(n*(a-origin), axis=1), det, out=np.zeros(len(det)), where=abs(det) > 1.e-10)
        point = origin+t[:, None]*direction
        inside = t > 1.e-6
        for p, q in ((a, b), (b, c), (c, a)):
            inside &= np.sum(np.cross(q-p, point-p)*n, axis=1) >= -1.e-13
        if not inside.any():
            return None, None
        first = np.argmin(np.where(inside, t, np.inf))
        return self.materials[first], point[first]

    def test_geometry(self):
        for doc, parts, generated in ((self.site, self.parts, station.station()),
                                      (self.link, self.steel, station.chain())):
            self.assertEqual(doc["asset"]["generator"], station.VERSION)
            self.assertEqual(doc["asset"]["extras"]["seed"], station.SEED)
            self.assertEqual(len(doc["meshes"][0]["primitives"]), len(parts))
            self.assertEqual(set(parts), set(generated.parts))
            for label, points, normals, uv, triangles in generated.batches():
                attrs, faces = parts[label]
                p, n = attrs["POSITION"], attrs["NORMAL"]
                np.testing.assert_allclose(p, points, atol=2.e-6)
                np.testing.assert_allclose(n, normals, atol=2.e-6)
                np.testing.assert_array_equal(faces, triangles)
                self.assertEqual(len(np.unique(faces)), len(p))
                self.assertTrue(np.isfinite(p).all())
                self.assertTrue(np.allclose(np.linalg.norm(n, axis=1), 1.))
                a, b, c = p[faces].transpose(1, 0, 2)
                cross = np.cross(b-a, c-a)
                self.assertGreater(np.min(np.sum(cross[:, None, :]*n[faces], axis=2)), 0., label)
                if "TEXCOORD_0" in attrs:
                    np.testing.assert_allclose(attrs["TEXCOORD_0"], uv, atol=2.e-6)
                if station.MATERIALS[label] is None:
                    tangent = attrs["TANGENT"]
                    self.assertTrue(np.allclose(np.linalg.norm(tangent[:, :3], axis=1), 1.))
                    self.assertTrue(np.allclose(np.sum(tangent[:, :3]*n, axis=1), 0., atol=1.e-6))
                    self.assertTrue((abs(tangent[:, 3]) == 1.).all())

    def test_embedded_maps(self):
        for doc in (self.site, self.link):
            for mat in doc["materials"]:
                name = mat["name"]
                pbr = mat["pbrMetallicRoughness"]
                if name == "reef-life":
                    self.assertTrue(mat["doubleSided"])
                    maps, originals = (pbr["baseColorTexture"],), (station.life_map(),)
                elif station.MATERIALS[name] is None:
                    maps = (pbr["baseColorTexture"], mat["normalTexture"], pbr["metallicRoughnessTexture"])
                    originals = station.finish(name)
                else:
                    continue
                for binding, pixels in zip(maps, originals):
                    index = doc["textures"][binding["index"]]["source"]
                    png = payload(doc["images"][index]["uri"])
                    with Image.open(io.BytesIO(png)) as texture:
                        expected = np.clip(pixels, 0., 255.)
                        np.testing.assert_allclose(np.asarray(texture), expected, rtol=0., atol=.501)

    def test_load_points(self):
        # 拉直时，两节内弧的距离等于长轴外径减两倍钢棒直径。
        points = self.steel["mooring"][0]["POSITION"]
        np.testing.assert_allclose(np.ptp(points, axis=0), [.19, .32, .04], atol=.004)
        np.testing.assert_allclose(np.ptp(points[:, 1])-2*.04, .24, atol=1.e-6)
        eye = np.array([0., -10.25, 0.])
        mat, seat = self.first_hit(eye, np.array([0., 1., 0.]))
        self.assertEqual(mat, "alloy")
        self.assertAlmostEqual(seat[1]-eye[1], .085, places=4)
        mat, _ = self.first_hit(eye+.065*station.Y, station.Z)
        self.assertNotEqual(mat, "alloy")

    def test_light_clearance_and_blockers(self):
        light = np.array([-2.4, -7.8, -1.6])
        glass, = [m for m in self.site["materials"] if m["name"] == "lens"]
        red, green, blue = glass["emissiveFactor"]
        self.assertTrue(red > green > blue > 0)
        self.assertIn("KHR_materials_emissive_strength", self.site["extensionsUsed"])
        strength = glass["extensions"]["KHR_materials_emissive_strength"]["emissiveStrength"]
        self.assertGreater(strength, 1.)
        for x, z, r in ((.8, -.5, .14), (2.6, .9, .12)):
            direction = np.array([1., -.32, (z-light[2])/(x-light[0])])
            mat, point = self.first_hit(light, direction)
            self.assertIn(mat, {"yellow", "ceramic", "oxide"})
            self.assertAlmostEqual(np.linalg.norm(point[[0, 2]]-[x, z]), r, delta=.008)
        for azimuth in (.05, .82):
            _, point = self.first_hit(light, np.array([1., -.32, azimuth]))
            self.assertTrue(point is None or point[0] > 2.6)

    def test_red_marks(self):
        origin = np.array([12., -10., 5.])
        for distance, angle in ((2., -20.), (7., 0.), (15., 20.)):
            t = np.deg2rad(angle)
            mat, hit = self.first_hit(origin, np.array([np.sin(t), 0., -np.cos(t)]))
            self.assertEqual(mat, "calibration")
            self.assertAlmostEqual(np.linalg.norm(hit-origin), distance, places=5)
            self.assertAlmostEqual(hit[1], -10., places=5)

    def test_markers_hidden_from_descent(self):
        camera = np.array([-.55, -5.10, 4.60])
        for distance, angle in ((7., 0.), (15., 20.)):
            t = np.deg2rad(angle)
            target = np.array([12., -10., 5.])+distance*np.array([np.sin(t), 0., -np.cos(t)])
            mat, _ = self.first_hit(camera, target-camera)
            self.assertNotIn(mat, {None, "calibration"})


if __name__ == "__main__":
    unittest.main()
