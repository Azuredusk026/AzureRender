import unittest
import numpy as np

from native_render.atrium_surface_probe import constant_albedo_trial, surface_mask


class SurfaceTests(unittest.TestCase):
    def test_interpolated_inverse_depth_and_occluder(self):
        # Projected vertices occupy pixel centres (0,0), (2,0) and (0,2).
        triangle = [[0, 0, 1], [4, 0, 2], [0, -4, 2]]
        depth = [[1, 4/3, 2], [1.5, 2, 2], [1, 2, 2]]
        expected = [[True, True, True], [False, True, False], [False, False, False]]
        for face in (triangle, triangle[::-1]):
            self.assertEqual(surface_mask([face], depth, 1., [.5, .5], .1, .01).tolist(), expected)

    def test_exclude_clipped_or_invalid_geometry(self):
        triangle = [[0, 0, .05], [1, 0, 2], [0, -1, 2]]
        self.assertFalse(surface_mask([triangle], [[.05]], 1., [.5, .5], .1, .01).any())
        for z in ([], [[np.nan]]):
            with self.assertRaises(ValueError):
                surface_mask([triangle], z, 1., [.5, .5], .1, .01)

    def test_median_and_unrelated_material_inputs(self):
        pbr = dict(baseColorTexture=dict(index=1), metallicRoughnessTexture=dict(index=0))
        doc = dict(materials=[dict(pbrMetallicRoughness=pbr)])
        rgb = np.array([[0, 0, 0], [255, 255, 255], [10, 128, 255]], np.uint8)
        result = constant_albedo_trial(doc, rgb)
        probe = result["materials"][0]["pbrMetallicRoughness"]
        self.assertIn("baseColorTexture", pbr)
        self.assertNotIn("baseColorTexture", probe)
        self.assertEqual(probe["metallicRoughnessTexture"], dict(index=0))
        np.testing.assert_allclose(probe["baseColorFactor"], [10/255/12.92, .2158605, 1., 1.])
        doc["materials"][0]["alphaMode"] = "BLEND"
        with self.assertRaises(ValueError):
            constant_albedo_trial(doc, rgb)
        with self.assertRaises(ValueError):
            constant_albedo_trial(result, rgb)
