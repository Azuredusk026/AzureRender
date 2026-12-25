"""从发布模型读取绑定姿态和动画关键帧，复核骨骼、法线及蒙皮。"""
import json
import unittest

import numpy as np

from test_station import PROJECT, decode, mesh_data
from marine_gltf import Gltf


def animated(doc, attrs):
    """线性混合蒙皮。模型采用平移绑定姿态和共用采样时钟的旋转通道。"""
    read = mesh_data(doc)
    skin, = doc["skins"]
    clip, = doc["animations"]
    local, parents = {}, {}
    for i in skin["joints"]:
        node = doc["nodes"][i]
        matrix = np.eye(4)
        matrix[:3, 3] = node["translation"]
        local[i] = matrix
        for child in node.get("children", ()):
            parents[child] = i
    curves = {}
    samples = None
    for channel in clip["channels"]:
        target = channel["target"]
        sampler = clip["samplers"][channel["sampler"]]
        if target["path"] != "rotation" or sampler["interpolation"] != "LINEAR":
            raise ValueError("错误的旋转通道")
        times = read(sampler["input"]).ravel()
        track = read(sampler["output"])
        if samples is None:
            samples = times
        np.testing.assert_array_equal(times, samples)
        np.testing.assert_array_equal(track[0], track[-1])
        np.testing.assert_allclose(np.linalg.norm(track, axis=1), 1., atol=1.e-6)
        if target["node"] in curves or np.any(np.sum(track[1:]*track[:-1], axis=1) < .98):
            raise ValueError("重复通道或旋转跳变")
        curves[target["node"]] = track
    inverse = read(skin["inverseBindMatrices"]).reshape(-1, 4, 4).transpose(0, 2, 1)
    joints, weights = attrs["JOINTS_0"], attrs["WEIGHTS_0"]
    p = np.column_stack((attrs["POSITION"], np.ones(len(joints))))
    frames = []
    for t in range(-1, len(samples)):
        absolute = {}
        for i in skin["joints"]:
            value = local[i].copy()
            if t >= 0 and i in curves:
                x, y, z, w = curves[i][t]
                cross = np.array([[0., -z, y], [z, 0., -x], [-y, x, 0.]])
                value[:3, :3] += 2.*(w*cross+cross@cross)
            absolute[i] = absolute[parents[i]]@value if i in parents else value
        pose = np.stack([absolute[i] for i in skin["joints"]])@inverse
        if t == -1:
            np.testing.assert_allclose(pose, np.broadcast_to(np.eye(4), pose.shape), atol=1.e-6)
            continue
        points = np.zeros((len(joints), 3))
        for bones, scale in zip(joints.T, weights.T):
            if np.any(scale):
                points += scale[:, None]*np.einsum("ijk,ik->ij", pose[bones, :3], p)
        frames.append(points)
    return samples, np.stack(frames)


def verify_sweep(site, frames, faces):
    """把珊瑚与设备表面采样到 25 毫米的体素，向各侧扩张一格。"""
    pitch = .025
    lo = np.floor(frames.min(axis=(0, 1))/pitch)-3
    hi = np.ceil(frames.max(axis=(0, 1))/pitch)+3
    filled = np.zeros((hi-lo+1).astype(int), bool)

    def cell(x):
        return np.rint(x/pitch-lo).astype(int)

    for label, p, _, _, f in site.batches():
        if label in ("silt", "basalt", "nacre", "calibration"):
            continue
        tri = p[f]
        local = ((tri.min(1) <= hi*pitch) & (tri.max(1) >= lo*pitch)).all(1)
        tri = tri[local]
        edges = np.roll(tri, 1, axis=1)-tri
        divisions = np.ceil(np.linalg.norm(edges, axis=2).max(1)/(.8*pitch)).astype(int)
        for n in np.unique(divisions):
            i, j = np.tril_indices(n+1)
            bary = np.stack([1.-i/n, (i-j)/n, j/n], axis=1)
            points = cell((bary@tri[divisions == n]).reshape(-1, 3))
            inside = ((points >= 0) & (points < filled.shape)).all(1)
            filled[tuple(points[inside].T)] = True

    for axis in range(3):
        view = np.moveaxis(filled, axis, 0)
        view[1:-1] |= view[:-2] | view[2:]
    for step, points in enumerate(frames):
        a, b, c = points[faces].transpose(1, 0, 2)
        for q in (points, (a+b)*.5, (b+c)*.5, (c+a)*.5, (a+b+c)/3.):
            mask = filled[tuple(cell(q).T)]
            if mask.any():
                raise AssertionError(f"海草第 {step} 个姿态进入珊瑚或设备的保留间隙，位置 {q[mask][0]}")


class MarineMotionTests(unittest.TestCase):
    def rig(self, name, count, duration):
        doc, parts = decode(name)
        self.assertEqual(doc["nodes"][0]["skin"], 0)
        self.assertEqual(len(doc["skins"][0]["joints"]), count)
        self.assertTrue(doc["materials"][0]["doubleSided"])
        (attrs, faces), = parts.values()
        p, n, tang = attrs["POSITION"], attrs["NORMAL"], attrs["TANGENT"]
        self.assertTrue(np.isfinite(p).all())
        self.assertEqual(len(np.unique(faces)), len(p))
        np.testing.assert_allclose(np.linalg.norm(n, axis=1), 1., atol=1.e-6)
        np.testing.assert_allclose(np.linalg.norm(tang[:, :3], axis=1), 1., atol=1.e-6)
        np.testing.assert_allclose((n*tang[:, :3]).sum(1), 0., atol=1.e-6)
        self.assertTrue((abs(tang[:, 3]) == 1.).all())
        joints, weights = attrs["JOINTS_0"], attrs["WEIGHTS_0"]
        self.assertEqual(int(joints.max()), count-1)
        self.assertTrue(np.all(weights >= 0.))
        np.testing.assert_allclose(weights.sum(1), 1., atol=1.e-6)
        self.assertEqual(set(np.unique(joints[weights > 0.])), set(range(count)))
        times, frames = animated(doc, attrs)
        self.assertEqual(times[0], 0.)
        self.assertAlmostEqual(times[-1], duration)
        self.assertTrue(np.all(np.diff(times) > 0.))
        np.testing.assert_array_equal(frames[0], frames[-1])
        self.assertTrue(np.isfinite(frames).all())
        return attrs, frames, faces

    def test_meadow(self):
        from reef_life import meadow
        from station import station
        site = station()
        self.assertEqual(json.loads(meadow(site)), json.loads((PROJECT/"assets/meadow.gltf").read_bytes()))
        attrs, frames, faces = self.rig("meadow", 111, 9.)
        weights, bones = attrs["WEIGHTS_0"][:, 1], attrs["JOINTS_0"][:, 1]
        roots, tips = weights == 0., weights > .9
        self.assertEqual(len(np.unique(bones[roots])), 110)
        self.assertEqual(len(np.unique(bones[tips])), 110)
        np.testing.assert_array_equal(frames[:, roots], np.broadcast_to(attrs["POSITION"][roots], frames[:, roots].shape))
        span = np.linalg.norm(np.ptp(frames[:, tips], axis=0), axis=1)
        self.assertGreater(np.median(span), .08)
        self.assertLess(span.max(), .75)
        self.assertLess(np.max(np.linalg.norm(np.diff(frames, axis=0), axis=2)), .1)
        from reef_bed import reef_height
        ground = reef_height(site)
        # 叶柄的第二圈也可能静止。只有首圈必须在附着面以下。
        stem = (attrs["TEXCOORD_0"][:, 1]*2. % 1.) < .095
        self.assertEqual(len(np.unique(bones[stem])), 110)
        self.assertTrue(roots[stem].all())
        root_vertices = attrs["POSITION"][stem]
        for x, y, z in root_vertices:
            self.assertLess(y, ground(x, z)[1]+.001)
        verify_sweep(site, frames, faces)

    def test_bad_skeleton(self):
        joints = [(0, 0, 0), (1, 0, 0)]
        valid = np.array([[0., 0., 0., 1.], [0., 0., 0., 1.]])
        for parents, track in (((-1, 1), valid), ((-1, 0), None), ((-1, 0), np.eye(4)[:2]),
                               ((-1, 0), valid*2.)):
            with self.assertRaises(ValueError):
                Gltf("invalid", "test").rig("turn", joints, parents, [0., 1.], (None, track))
        for times in ([0., 0.], [0., np.nan], [1., 2.], [0.]):
            with self.assertRaises(ValueError):
                Gltf("invalid", "test").rig("turn", joints, (-1, 0), times, (None, valid))

    def test_yellowtail(self):
        import reef_fish
        self.assertEqual(json.loads(reef_fish.encode()), json.loads((PROJECT/"assets/yellowtail.gltf").read_bytes()))
        attrs, frames, _ = self.rig("yellowtail", 7, .52)
        x, y, z = attrs["POSITION"].T
        self.assertAlmostEqual(np.ptp(x), .423, delta=.002)
        # 鱼群避让采用整个游动周期共用的局部包围盒。
        self.assertTrue((abs(frames + [.033, 0., 0.]) <= [.216, .101, .086]).all())
        sway = np.ptp(frames[:, :, 2], axis=0)
        self.assertGreater(sway[x < -.23].mean(), .08)
        self.assertLess(sway[x > .09].max(), .012)
        for side in (1, -1):
            fin = side*z > .052
            self.assertTrue(np.any(fin))
            self.assertGreater(np.ptp(frames[:, fin, 1], axis=0).mean(), .008)
        self.assertLess(np.max(np.linalg.norm(np.diff(frames, axis=0), axis=2)), .035)
