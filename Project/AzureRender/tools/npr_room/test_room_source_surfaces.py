import unittest

from tools.npr_room.room_source_surfaces import shadow_inputs, shadow_textures


class SourceSurfaceTests(unittest.TestCase):
    def test_authored_border_and_strength_control_independent_inputs(self):
        params = {"_ShadowBorder": .6, "_ShadowBlur": .2, "_ShadowColorType": 0, "_ShadowReceive": 1}
        values = {"_UseShadow": 1, "_ShadowStrength": .75}
        color = {"_ShadowColor": dict(r=.25, g=.5, b=1, a=.8)}
        shade = shadow_inputs(values, color, params)
        self.assertEqual(shade["color"], [.55, .7, 1])
        ramp, lut = shadow_textures(shade)
        self.assertEqual((ramp.size, lut.size), ((256, 1), (256, 16)))
        self.assertEqual((ramp.getpixel((100, 0))[3], ramp.getpixel((200, 0))[3]), (0, 255))
        self.assertTrue(0 < ramp.getpixel((153, 0))[3] < 255)
        self.assertEqual(lut.getpixel((0, 0)), (0, 0, 0, 255))
        white = lut.getpixel((255, 15))
        self.assertTrue(white[0] < white[1] < white[2] == 255)
        with self.assertRaises(ValueError):
            shadow_inputs(values, color, params | {"_ShadowColorType": 1})

    def test_hard_border_uses_authored_transition_without_smoothing(self):
        shade = shadow_inputs({"_UseShadow": 1, "_ShadowStrength": 1},
                              {"_ShadowColor": dict(r=1, g=.5, b=.2, a=1)},
                              {"_ShadowBorder": .25, "_ShadowBlur": 0, "_ShadowColorType": 0, "_ShadowReceive": 1})
        ramp, _ = shadow_textures(shade)
        self.assertEqual((ramp.getpixel((63, 0))[3], ramp.getpixel((64, 0))[3]), (0, 255))
