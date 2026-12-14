import unittest
import numpy as np

from native_render.atrium_surface_probe import (
    constant_albedo_trial, rank_surfaces, surface_mask, surface_owners, tinted_albedo_trial,
)


class SurfaceTests(unittest.TestCase):
    def test_instances_share_an_owner_and_conflicts_stay_ambiguous(self):
        a = [[[0, 0, 1], [2, 0, 1], [0, -2, 1]]]
        b = [[[1, 0, 1], [3, 0, 1], [1, -2, 1]]]

        def project(pairs):
            return surface_owners(pairs, np.ones((2, 4)), 1., [.5, .5], .1, .01)

        expected = [[2, -1, -1, 1], [2, -1, 1, 0]]
        pairs = [(2, a), (1, b), (2, a)]
        for order in (pairs, reversed(pairs)):
            np.testing.assert_array_equal(project(order), expected)
        with self.assertRaises(ValueError):
            project([(0, a)])

    def test_rank_by_full_frame_contribution_and_account_for_remainder(self):
        ids = np.array([[1, 1, 2], [0, -1, 3]])
        loss = np.array([[.1, .1, .6], [.3, .4, .5]])
        rgb = np.zeros((2, 3, 3), np.uint8)
        actual = rgb.copy()
        actual[0, 2] = [255, 0, 0]
        result = rank_surfaces(ids, loss, rgb, actual, ids != 3, limit=1)
        row, = result["top"]
        self.assertEqual(row["id"], 2)
        self.assertEqual(row["albedoMae"], 85)
        self.assertAlmostEqual(row["loss"], .6/6)
        self.assertAlmostEqual(result["loss"], 1.5/6)
        for name, value in (("ambiguous", .4), ("unmatched", .3), ("other", .2)):
            self.assertAlmostEqual(result[name]["loss"], value/6)
        for bad in (loss[:, :2], loss*np.nan):
            with self.assertRaises(ValueError):
                rank_surfaces(ids, bad, rgb, rgb, ids != 3)
        empty = rank_surfaces(ids, loss, rgb, rgb, ids == 4)
        self.assertEqual((empty["pixels"], empty["loss"], empty["top"]), (0, 0, []))

    def test_tint_uses_linear_ratio_without_replacing_texture_or_uv(self):
        pbr = dict(baseColorTexture=dict(index=2, texCoord=1), metallicRoughnessTexture=dict(index=3))
        doc = dict(materials=[dict(pbrMetallicRoughness=pbr)])
        native = np.array([[144, 0, 255]], np.uint8)
        local = np.array([[151, 128, 255]], np.uint8)
        trial = tinted_albedo_trial(doc, native, local)
        result = trial["materials"][0]["pbrMetallicRoughness"]
        np.testing.assert_allclose(result.pop("baseColorFactor"), [.901202812, 0., 1., 1.])
        self.assertEqual(result, pbr)
        for bad in (native, local.repeat(2, axis=0), local.astype(float), local // 2):
            with self.assertRaises(ValueError):
                tinted_albedo_trial(doc, native, bad)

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
