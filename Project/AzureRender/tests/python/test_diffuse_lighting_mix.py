import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import unittest

from convert_material_semantics import mix_diffuse_lighting


class DiffuseLightingTests(unittest.TestCase):
    def test_textured_dielectric(self):
        binding = {'index': 2, 'texCoord': 1}
        source = {'name': 'cloth', 'pbrMetallicRoughness': {
            'metallicFactor': 0, 'roughnessFactor': .4, 'baseColorTexture': binding,
            'baseColorFactor': [.8, .4, .2, .7]}}
        original = copy.deepcopy(source)
        mixed = mix_diffuse_lighting(source, .25)
        self.assertEqual(source, original)
        pbr = mixed['pbrMetallicRoughness']
        self.assertEqual(pbr['baseColorFactor'][3], .7)
        for actual, expected in zip(pbr['baseColorFactor'], [.6, .3, .15]):
            self.assertAlmostEqual(actual, expected)
        self.assertEqual(mixed['emissiveFactor'], [.2, .1, .05])
        self.assertEqual(mixed['emissiveTexture'], binding)
        self.assertEqual(pbr['roughnessFactor'], .4)

    def test_constant_color_and_neutral_control(self):
        source = {'pbrMetallicRoughness': {'metallicFactor': 0}}
        self.assertEqual(mix_diffuse_lighting(source, 0), source)
        mixed = mix_diffuse_lighting(source, 1)
        self.assertEqual(mixed['emissiveFactor'], [1, 1, 1])
        self.assertNotIn('emissiveTexture', mixed)

    def test_incompatible_semantics(self):
        for source in [{}, {'pbrMetallicRoughness': {'metallicFactor': 0},
                            'emissiveFactor': [0, .1, 0]}]:
            with self.assertRaises(ValueError):
                mix_diffuse_lighting(source, .15)


if __name__ == '__main__':
    unittest.main()
