import unittest

from tools.npr_room.room_strands import digest, encode, strand_material


class StrandTests(unittest.TestCase):
    def test_verified_conversion_and_idempotence(self):
        profile = {"class": "generic", "schemaVersion": 2, "features": ["diffuse-ramp"],
                   "styleParameters": [1, 1, 0, 0], "colorAdjustment": {},
                   "nprDiffuse": {"lightingInputs": "host-scene-radiance"},
                   "specularInput": {"source": "emissive-alpha"}}
        surface = {"extras": {"azureRenderMaterial": profile}, "pbrMetallicRoughness": {}}
        doc = {"surface": {"materials": [surface]}}
        before = encode(doc)
        hair = {"power": 100, "upperLimit": .015, "rampRow": 0, "strandShift": .2, "strength": .55}
        base = [.26, .4, .8, 1]
        surface["pbrMetallicRoughness"]["baseColorFactor"] = base
        surface["extras"]["azureRenderMaterial"] = {
            "class": "hair", "schemaVersion": 2, "features": ["diffuse-ramp", "hair-anisotropy"],
            "styleParameters": [1, 1, 0, .3], "hair": hair, "featureParameters": [1, 1, 1, 1],
            "radianceScale": 2.}
        after = encode(doc)
        recipe = dict(schemaVersion=1, before=digest(before), after=digest(after), hair=hair,
                      baseColorFactor=base, radianceScale=2., rim=.3)
        self.assertEqual(strand_material(before, recipe), after)
        self.assertEqual(strand_material(after, recipe), after)
        with self.assertRaisesRegex(ValueError, "Unrecognized"):
            strand_material(b"changed", recipe)
        with self.assertRaisesRegex(ValueError, "fingerprint"):
            strand_material(before, dict(recipe, radianceScale=1.))
        with self.assertRaisesRegex(ValueError, "Unsupported"):
            strand_material(before, dict(recipe, schemaVersion=2))
