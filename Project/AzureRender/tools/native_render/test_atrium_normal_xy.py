import unittest

import numpy as np

from .atrium_normal_xy import IDENTITY, bind, convert, decode


class NormalXYTests(unittest.TestCase):
    def test_filter_first(self):
        taps = np.array([[.500, .498], [.51, .502]])
        center = decode(taps.mean(0))
        np.testing.assert_array_equal(center, [0, 0, 1])
        self.assertGreater(decode(taps).mean(0)[0], 0)

    def test_threshold_is_strict_and_independent_per_axis(self):
        result = decode(np.array([[.5625, .56], [.44, .4375]]), .125)
        np.testing.assert_array_equal(result[:, :2], [[.125, 0], [0, -.125]])
        self.assertEqual(decode(np.array([1., 1.]))[2], 1/2048)
        self.assertGreater(decode(np.array([.501, .5]), 0)[0], 0)

    def test_invalid_threshold_and_sample(self):
        for bad in (-1., 1., np.nan):
            with self.assertRaises(ValueError):
                decode(np.zeros(2), bad)
        with self.assertRaises(ValueError):
            decode(np.array([np.nan, .2]))

    def test_packed_roughness_and_alpha_are_unchanged(self):
        data = np.array([[[127, 128, 36, 249]]], dtype=np.uint8)
        np.testing.assert_array_equal(convert(data), [[[127, 127, 36, 249]]])
        np.testing.assert_array_equal(convert(convert(data)), data)
        with self.assertRaises(ValueError):
            convert(np.zeros((2, 2, 3), np.uint8))

    @staticmethod
    def fixture():
        pbr = dict(baseColorTexture=dict(index=2), metallicRoughnessTexture=dict(index=0))
        material = dict(pbrMetallicRoughness=pbr, normalTexture=dict(index=1))
        profile = dict(surface=dict(materials=[material], textures=[dict(source=i) for i in [2, 0, 1]]),
                       textures={str(i): dict(asset=k, usage="linear") for i, k in enumerate("nba")})
        return profile, dict(dependencies=list("bna"))

    def test_rebind_only_the_normal_and_its_dependency(self):
        original, meta = self.fixture()
        doc, altered = bind(original, meta, authored=True)
        self.assertEqual(doc["textures"]["0"]["asset"], IDENTITY)
        self.assertEqual(altered["dependencies"], ["b", IDENTITY, "a"])
        self.assertEqual((original, meta), self.fixture())
        ablation, unchanged = bind(original, meta, authored=False)
        self.assertEqual(ablation["textures"], original["textures"])
        self.assertEqual(meta, unchanged)
        self.assertEqual(ablation["surface"], doc["surface"])

    def test_reject_aliases_missing_dependencies_and_reapplication(self):
        original, meta = self.fixture()
        doc, changed = bind(original, meta, authored=True)
        with self.assertRaises(ValueError):
            bind(doc, changed, authored=True)
        with self.assertRaises(ValueError):
            bind(original, dict(dependencies=["a", "b"]), authored=True)
        original["textures"]["0"]["usage"] = "albedo"
        with self.assertRaises(ValueError):
            bind(original, meta, authored=True)


if __name__ == "__main__":
    unittest.main()
