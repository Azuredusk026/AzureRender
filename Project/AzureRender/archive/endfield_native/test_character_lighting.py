import unittest

from prepare_character_lighting import bind_reflection, validate_layer


class CharacterLightingTests(unittest.TestCase):
    def test_preserves_diffuse_and_selects_authored_layer(self):
        profile = {"class": "fabric", "features": ["diffuse-ramp"],
                   "nprDiffuse": {"rampComposition": "view-ramp-alpha"},
                   "environmentLighting": {"diffuse": "global-environment", "globalIntensity": .5}}
        for layer in (0, 32):
            bind_reflection(profile, layer)
            self.assertEqual(profile["features"].count("r11g11b10-output"), 1)
            self.assertEqual(profile["environmentLighting"], {
                "diffuse": "global-environment", "globalIntensity": .5,
                "reflection": "scene", "reflectionLayer": layer, "specularModel": "ggx-multiscatter-fit"})

    def test_rejects_other_projection(self):
        with self.assertRaises(ValueError):
            bind_reflection({"class": "fabric", "nprDiffuse": {"rampComposition": "view-facing-mask"}}, 3)

    def test_atlas_isolation_across_mips(self):
        import struct
        header = struct.pack("<8s4I4f2I", b"AZOA0001", 2, 2, 2, 2, 1, 1, 0, 0, 1, 0)
        original = header + bytes(40)
        updated = bytearray(original)
        updated[64] = updated[84] = 1
        validate_layer(original, updated, 1)
        for offset in (48, 80, 0):
            broken = updated.copy()
            broken[offset] ^= 1
            with self.assertRaises(ValueError):
                validate_layer(original, broken, 1)
        with self.assertRaises(ValueError):
            validate_layer(original, updated, 2)
