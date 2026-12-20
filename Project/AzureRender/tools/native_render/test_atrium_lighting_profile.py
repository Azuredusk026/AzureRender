import copy
import tempfile
import unittest

import numpy as np

from .atrium_lighting_profile import accessor, apply, derive, diffuse, rasterize, world_transform
from .indirect_light_fixture import component, node


class LightingProfileTests(unittest.TestCase):
    def test_world_basis_preserves_parent_reflection(self):
        root = node("root", (1, 0, 2), scale=(-1., 1., 1.))
        local = node("receiver", (2, 1, 3), rotation=(90, 0, 0))
        local["parentId"] = "root"
        scene = dict(nodes=[root, local])
        world = world_transform(scene, local)
        np.testing.assert_allclose(world[:3, 3], [-1., 1., 5.])
        np.testing.assert_allclose(world[:3, 2], [0., 1., 0.], atol=1.e-6)
        root["parentId"] = "receiver"
        with self.assertRaises(ValueError):
            world_transform(scene, local)

    def test_linear_metal_and_repeat(self):
        base = np.array([[[128, 0, 255], [255, 255, 255]]], np.uint8)
        orm = np.array([[[255, 255, 0], [255, 0, 255]]], np.uint8)
        rgb = diffuse(base, orm, np.array([[-.85, 0.], [.75, 0.]]))
        np.testing.assert_allclose(rgb, [[.2158605, 0., 1.], [0., 0., 0.]], atol=1.e-6)

    def test_area_and_depth(self):
        points = np.array([[0., 1., 0.], [2., 1., 0.], [0., 1., 1.], [2., 1., 1.]])
        triangles = points[[[0, 1, 2], [2, 1, 3]]]
        coords = triangles[:, :, [0, 2]]
        canvas = np.zeros((12, 12, 3))
        depth = np.full((12, 12), -np.inf)
        red = np.array([[[255, 0, 0]]])
        for y, color in ((0, red), (-1, red*0)):
            rasterize(triangles + [0, y, 0], coords, [color, red*0], np.zeros(2), .25, canvas, depth)
        self.assertEqual(int(np.isfinite(depth).sum()), 32)
        np.testing.assert_allclose(canvas.sum((0, 1)), [32., 0., 0.])

    def test_stride_and_length(self):
        data = np.array([[0., 1., 2., 3.], [0., 4., 5., 6.]], dtype="<f4")
        view = dict(buffer=0, byteLength=32, byteStride=16)
        desc = dict(bufferView=0, count=2, byteOffset=4, type="VEC3", componentType=5126)
        doc = dict(bufferViews=[view], accessors=[desc])
        np.testing.assert_equal(accessor(doc, data.tobytes(), 0), data[:, 1:])
        view["byteLength"] = 31
        with self.assertRaises(ValueError):
            accessor(doc, data.tobytes(), 0)

    def test_moving_sources_only_mark_animators_and_preserve_geometry(self):
        actor = node("actor", (0, 1, 0), components=[component("azure.animator", {})])
        wall = node("wall", (0, 0, 1))
        scene = dict(nodes=[actor, wall],
                     renderSettings=dict(screenSpaceReflection=dict(strength=.5, maxDistance=25.)))
        profile = dict(aperture=dict(center=[0, 0, 0], width=16., height=32., thickness=.01))
        params = dict(bounce=False, moving_sources=True, max_roughness=.28, filter_radius=12)
        result = apply(scene, profile, **params)
        first, background, plane = result["nodes"]
        self.assertTrue(first["components"]["azure.planar-source"]["data"]["enabled"])
        self.assertEqual(background, wall)
        self.assertNotIn("azure.planar-source", actor["components"])
        mirror = plane["components"]["azure.planar-reflector"]["data"]
        self.assertTrue(mirror["markedOnly"])
        self.assertEqual((mirror["maxRoughness"], mirror["filterRadius"]), (.28, 12))
        for overrides in (dict(plane=False), dict(filter_radius=-1), dict(filter_radius=13),
                          dict(max_roughness=.001), dict(max_roughness=1.1)):
            with self.assertRaises(ValueError):
                apply(scene, profile, **{**params, **overrides})
        with self.assertRaises(ValueError):
            apply(result, profile, **params)
        scene["nodes"].pop(0)
        with self.assertRaises(ValueError):
            apply(scene, profile, **params)

    def test_transport_options_preserve_inputs(self):
        capsule = component("azure.character", dict(radius=.3, halfHeight=.6, centerOffset=.9))
        ssr = dict(maxRoughness=.7, strength=.5, maxDistance=32.)
        src = dict(nodes=[node("hero", (0, 0, 0), components=[capsule])],
                   renderSettings=dict(screenSpaceReflection=ssr))
        snapshot = copy.deepcopy(src)
        profile = dict(aperture=dict(center=[0, 0, 0], width=16., height=32., thickness=.01),
                       patches=[node("patch", (0, 0, 0))])
        self.assertEqual(apply(src, profile, False, False), snapshot)
        result = apply(src, profile)
        self.assertEqual(src, snapshot)
        self.assertEqual(len(result["nodes"]), 4)
        self.assertIn("azure.indirect-light-blocker", result["nodes"][0]["components"])
        self.assertEqual(result["nodes"][-1]["components"]["azure.planar-reflector"]["data"]["strength"], .5)
        for kwargs in (dict(scale=0), dict(intensity=float("nan")), dict(max_distance=-1)):
            with self.assertRaises(ValueError):
                apply(src, profile, **kwargs)
        with self.assertRaises(ValueError):
            apply(result, profile)
        with tempfile.TemporaryDirectory() as folder:
            with self.assertRaises(FileNotFoundError):
                derive(folder)


if __name__ == "__main__":
    unittest.main()
