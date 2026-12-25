"""从随工程发布的 glTF 核对观测相机、系泊环和标板的位置。"""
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


def mesh_data(doc):
    raw = payload(doc["buffers"][0]["uri"])

    def read(i):
        item = doc["accessors"][i]
        view = doc["bufferViews"][item["bufferView"]]
        dtype = {5126: "<f4", 5123: "<u2", 5125: "<u4"}[item["componentType"]]
        data = np.frombuffer(raw, dtype=dtype, offset=view["byteOffset"],
                             count=view["byteLength"]//np.dtype(dtype).itemsize)
        return data.reshape(item["count"], -1)

    return read


def decode(name):
    doc = json.loads((PROJECT/"assets"/(name+".gltf")).read_bytes())
    read = mesh_data(doc)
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

    def test_sand_texture_follows_world_contacts(self):
        from reef_bed import SAND_SPAN, SAND_TEXTURE, sand_centres, sand_grid, sand_uv
        k, _ = sand_grid()
        axis = np.abs(k) <= SAND_SPAN*.5
        centres = sand_centres(SAND_TEXTURE)
        for uv, positions, middle in zip(sand_uv(), centres, (.12, -1.9)):
            self.assertTrue(np.all(np.diff(uv)>0.))
            self.assertGreater(uv.min(), 0.)
            self.assertLess(uv.max(), 1.)
            self.assertTrue(np.all(np.diff(positions)>0.))
            local = np.abs(positions-middle) < 1.25
            self.assertLess(np.max(np.gradient(positions)[local]), .0035)
            self.assertLess(np.max(np.gradient(positions)[np.abs(positions)<6.5]), .025)
            # 纹素反算世界坐标后，按三角面的线性 UV 插值应回到纹素中心。
            valid = np.abs(positions) <= SAND_SPAN*.5
            expected = (np.arange(SAND_TEXTURE)+.5)/SAND_TEXTURE
            np.testing.assert_allclose(np.interp(positions[valid], k[axis], uv[axis]), expected[valid], atol=1.e-7)

    def test_outer_shelf_does_not_smear_at_chart_boundary(self):
        from reef_bed import SAND_TEXTURE, sand_centres, sand_grid, sand_uv
        k, _ = sand_grid()
        centre = (k[1:]+k[:-1])*.5
        for uv, positions in zip(sand_uv(), sand_centres(SAND_TEXTURE)):
            pitch = np.diff(k)/(np.diff(uv)*SAND_TEXTURE)
            # 外侧岩架仍在下潜和仰视镜头内，限制每个纹素覆盖的世界宽度。
            self.assertLess(pitch[abs(centre)<10.].max(), .08)
            ratio = pitch[1:]/pitch[:-1]
            self.assertLess(max(ratio.max(), 1./ratio.min()), 1.65)
            visible = abs(positions)<15.
            self.assertGreater(np.max(abs(positions[visible])), 14.)
            expected = (np.arange(SAND_TEXTURE)+.5)/SAND_TEXTURE
            np.testing.assert_allclose(np.interp(positions[visible], k, uv), expected[visible], atol=1.e-7)

    def test_buried_rock_faces(self):
        from reef_bed import above_sand, sand_grid, sand_surface
        # 角点都低于当地沙地，中间仍可能出露。跨沟的面须保留。
        k, grid = sand_grid()
        mid = len(k)//2
        broad = grid[[mid-70, mid+52, mid+35], [mid-37, mid, mid+48]].copy()
        broad[:, 1] -= .001
        deep = broad.copy()
        deep[:, 1] = grid[:, :, 1].min()-.005
        self.assertEqual(above_sand(np.stack((broad, deep))).tolist(), [True, False])
        attrs, faces = self.parts["basalt"]
        tri = attrs["POSITION"][faces].astype(float)
        self.assertTrue(above_sand(tri).all())
        self.assertTrue(np.any(sand_surface(tri[..., 0], tri[..., 2]) > tri[..., 1]))

    def test_geometry(self):
        for doc, parts, generated, version in ((self.site, self.parts, station.station(), station.VERSION),
                                               (self.link, self.steel, station.chain(), station.CHAIN_VERSION)):
            self.assertEqual(doc["asset"]["generator"], version)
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
                    a, b, c = attrs["TEXCOORD_0"][faces].transpose(1, 0, 2)
                    du, dv = b-a, c-a
                    handed = np.sign(du[:, 0]*dv[:, 1]-du[:, 1]*dv[:, 0])
                    self.assertTrue(np.all(tangent[faces, 3] == handed[:, None]), label)

    def test_embedded_maps(self):
        for doc in (self.site, self.link):
            for mat in doc["materials"]:
                name = mat["name"]
                pbr = mat["pbrMetallicRoughness"]
                if name == "reef-life":
                    self.assertTrue(mat["doubleSided"])
                if station.MATERIALS[name] is None:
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

    def test_colonies_intersect_actual_bed_triangles(self):
        """核对岩壁上的悬挑部分。每个群落的基部须与发布模型的岩面或沙面相交。"""
        from unittest.mock import patch
        import reef_life
        # 只复用生成器的分组和三角形顺序。相交判断使用导入前的实际 glTF 坐标。
        model = station.Model()
        for name in ("basalt", "silt"):
            attr, faces = self.parts[name]
            model.add(name, attr["POSITION"], attr["NORMAL"], attr["TEXCOORD_0"], faces)
        anchors = []
        height = reef_life.reef_height(model)

        def record(x, z):
            index = len(model.parts.get("reef-life", ()))
            anchors.append((index, x, z))
            return height(x, z)

        with patch.object(reef_life, "reef_height", return_value=record):
            reef_life.colonize(model)
        self.assertEqual(len(anchors), 57)
        offsets = np.cumsum([0]+[len(f) for _, _, _, f in model.parts["reef-life"]])
        life, faces = self.parts["reef-life"]
        self.assertEqual(offsets[-1], len(faces))
        ground = self.triangles[np.isin(self.materials, ("basalt", "silt"))]
        lo, hi = ground.min(1), ground.max(1)

        def crosses(a, b):
            # 测试 a 每条边和 b 所在平面，交点须落在三角形内部。
            p, q, r = b.transpose(1, 0, 2)
            normal = np.cross(q-p, r-p)
            for side in range(3):
                x, y = a[:, side], a[:, (side+1)%3]
                denominator = np.sum(normal*(y-x), axis=1)
                t = np.divide(np.sum(normal*(p-x), axis=1), denominator,
                              out=np.zeros(len(a)), where=abs(denominator)>1.e-13)
                points = x+t[:, None]*(y-x)
                hit = (t>0.) & (t<1.)
                for start, end in ((p, q), (q, r), (r, p)):
                    hit &= np.sum(normal*np.cross(end-start, points-start), axis=1) >= 0.
                if hit.any():
                    return True
            return False

        for i, x, z in anchors:
            # 第一段为主干、海绵管或脑纹珊瑚的壳体。
            stem = life["POSITION"][faces[offsets[i]:offsets[i+1]]].astype(float)
            lower, upper = stem.min(1), stem.max(1)
            nearby = (hi >= lower.min(0)).all(1) & (lo <= upper.max(0)).all(1)
            rock = ground[nearby]
            a, b = np.where((upper[:, None] >= lo[nearby]).all(2) &
                            (lower[:, None] <= hi[nearby]).all(2))
            with self.subTest(x=x, z=z):
                self.assertTrue(crosses(stem[a], rock[b]) or crosses(rock[b], stem[a]))

    def test_seafloor_contacts(self):
        from reef_bed import STARS, fragments, sand_surface
        p, faces = self.parts["silt"]
        # 在两个半格内部及接缝核对高度，保证贴地物件使用实际的三角面。
        samples = np.einsum("ijk,j->ik", p["POSITION"][faces], [.17, .39, .44])
        np.testing.assert_allclose(sand_surface(samples[:, 0], samples[:, 2]), samples[:, 1], atol=4.e-6)
        p = self.parts["nacre"][0]["POSITION"]
        pieces = list(fragments())
        fragments_on_sand = 0
        for (x, z, size, _, _, _), cells in pieces:
            if cells:
                continue
            local = p[np.hypot(p[:, 0]-x, p[:, 2]-z) < size*1.03]
            self.assertGreater(len(local), 40)
            gap = local[:, 1]-sand_surface(local[:, 0], local[:, 2])
            self.assertLess(gap.min(), -.05*size)
            self.assertGreater(gap.max(), .12*size)
            fragments_on_sand += 1
        self.assertGreater(fragments_on_sand, 60)
        for x, z, radius, _ in STARS:
            self.assertGreater(min(np.hypot(u-x, v-z)-radius-r for (u, v, r, *_), _ in pieces), .01)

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
        # 探照灯的原两条遮挡射线不随设备位置变化。
        for x, z, r, slope in ((1.312, -.324, .14, 1.1/3.2), (2.6, .9, .12, .5)):
            direction = np.array([1., -.32, slope])
            mat, point = self.first_hit(light, direction)
            self.assertIn(mat, {"yellow", "ceramic", "oxide"})
            self.assertAlmostEqual(np.linalg.norm(point[[0, 2]]-[x, z]), r, delta=.008)
        for azimuth in (.05, .82):
            _, point = self.first_hit(light, np.array([1., -.32, azimuth]))
            self.assertTrue(point is None or point[0] > 2.6)

    def test_equipment_clearance(self):
        # 按模型实际顶点核对两座混凝土基座的表面净距。
        base = self.parts["ballast"][0]["POSITION"][:, [0, 2]]
        centers = np.array([[0., 0.], [1.312, -.324]])
        radii = []
        for origin, radius in zip(centers, (.59, .42)):
            distance = np.linalg.norm(base-origin, axis=1)
            local = distance[distance < radius+.04]
            self.assertGreater(len(local), 24)
            self.assertAlmostEqual(float(local.max()), radius, delta=.01)
            radii.append(float(local.max()))
        self.assertGreater(np.linalg.norm(centers[1]-centers[0])-sum(radii), .30)

    def test_red_marks(self):
        origin = np.array([12., -10., 5.])
        for distance, angle in ((2., -20.), (7., 0.), (15., 20.)):
            t = np.deg2rad(angle)
            mat, hit = self.first_hit(origin, np.array([np.sin(t), 0., -np.cos(t)]))
            self.assertEqual(mat, "calibration")
            self.assertAlmostEqual(np.linalg.norm(hit-origin), distance, places=5)
            self.assertAlmostEqual(hit[1], -10., places=5)

    def test_markers_hidden_from_descent(self):
        camera = np.array([-.42, -5.16, 4.57])
        for distance, angle in ((7., 0.), (15., 20.)):
            t = np.deg2rad(angle)
            target = np.array([12., -10., 5.])+distance*np.array([np.sin(t), 0., -np.cos(t)])
            mat, _ = self.first_hit(camera, target-camera)
            self.assertNotIn(mat, {None, "calibration"})


if __name__ == "__main__":
    unittest.main()
