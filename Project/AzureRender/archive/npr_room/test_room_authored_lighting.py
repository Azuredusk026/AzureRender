"""Verify the import contract for constant additive Room surfaces."""

import unittest

from tools.npr_room.room_authored_lighting import constant_additive_material


def captured_surface(rgba):
    floats = {"_SrcBlend": 1, "_DstBlend": 1, "_ZWrite": 0, "_Cull": 0,
              "_AsUnlit": 1, "_ZTest": 0}
    return {
        "floats": [{"name": name, "value": value, "propertyBlock": False}
                   for name, value in floats.items()],
        "colors": [{"name": "_Color", "value": dict(zip("rgba", rgba)),
                    "propertyBlock": False}],
        "textures": [],
    }


class ConstantAdditiveMaterialTests(unittest.TestCase):
    def test_second_source_tint_and_composition(self):
        tint = [.08, .3, .65, 1]
        material = constant_additive_material(captured_surface(tint), "unit-white")
        native = material["surface"]["materials"][0]
        surface = native["extras"]["azureRenderMaterial"]["surface"]
        self.assertEqual(native["alphaMode"], "BLEND")
        self.assertTrue(native["doubleSided"])
        self.assertEqual(surface["tint"], tint)
        self.assertEqual(surface["composite"], "additive")
        self.assertEqual(material["textures"]["0"]["asset"], "unit-white")

    def test_nonconstant_inputs_are_rejected(self):
        for field, value in (("_SrcBlend", 5), ("_AsUnlit", .75), ("_ZWrite", 1)):
            with self.subTest(field=field):
                source = captured_surface([.2, .3, .6, 1])
                next(row for row in source["floats"] if row["name"] == field)["value"] = value
                with self.assertRaises(ValueError):
                    constant_additive_material(source, "unit-white")

    def test_texture_and_alpha_inputs_are_rejected(self):
        source = captured_surface([.2, .3, .6, 1])
        source["textures"] = [{"name": "_BaseMap", "texture": "original texture"}]
        with self.assertRaises(ValueError):
            constant_additive_material(source, "unit-white")
        with self.assertRaises(ValueError):
            constant_additive_material(captured_surface([.2, .3, .6, .5]), "unit-white")


if __name__ == "__main__":
    unittest.main()
