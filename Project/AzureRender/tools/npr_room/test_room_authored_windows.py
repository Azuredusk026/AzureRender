import unittest

import numpy as np

from tools.npr_room.room_window_authored_transforms import scene_instance, scene_window_transforms
from tools.npr_room.room_window_material_profiles import window_material
from tools.npr_room.room_window_motion import named_linear_translation


def vector(x, y, z):
    return dict(x=x, y=y, z=z)


def key(time, z, x_slope=0, z_slope=.5):
    return dict(time=time, value=vector(2, 3, z), weightedMode=0,
                inSlope=vector(x_slope, 0, z_slope), outSlope=vector(x_slope, 0, z_slope))


class TestAuthoredWindows(unittest.TestCase):
    def test_room_trs_preserves_parent_rotation_and_unity_handedness(self):
        angle = 2 ** -.5
        rows = {
            1: dict(m_LocalRotation={**vector(0, angle, 0), "w": angle},
                    m_LocalPosition=vector(1, 2, 3), m_LocalScale=vector(1, 1, 1), m_Father={"fileID": 0}),
            2: dict(m_LocalRotation={**vector(0, 0, 0), "w": 1},
                    m_LocalPosition=vector(0, 0, 2), m_LocalScale=vector(2, 3, 4), m_Father={"fileID": 1}),
        }
        source = type("Scene", (), {"read": staticmethod(rows.__getitem__)})()
        instance = scene_instance(scene_window_transforms(source)(2))
        np.testing.assert_allclose(instance["translation"], [3, 2, -3], atol=1e-12)
        np.testing.assert_allclose(instance["rotation"], [0, -90, 0], atol=1e-6)
        np.testing.assert_allclose(instance["scale"], [2, 3, 4], atol=1e-12)

    def test_looping_source_curve_flips_only_z_and_rejects_nonlinear_tangent(self):
        keys = [key(0, 0, -np.inf), key(12, 6)]
        raw = {"m_PositionCurves": [{"path": "MotionRoot", "curve": {"m_Curve": keys}}],
               "m_AnimationClipSettings": {"m_StartTime": 0, "m_StopTime": 12, "m_LoopTime": 1}}
        self.assertEqual(named_linear_translation(raw), ("MotionRoot", [0, 12], [(2, 3, 0), (2, 3, -6)]))
        keys[1]["inSlope"]["z"] = .75
        with self.assertRaisesRegex(ValueError, "nonlinear"):
            named_linear_translation(raw)

    def test_source_blend_and_uv_map_to_native_sprite_layers(self):
        uuid = "2455551b-9441-43f5-946a-ab3c73020346"
        transform = dict(m_Scale=dict(x=3, y=2), m_Offset=dict(x=.5, y=.25),
                         m_Texture=dict(fileID=2800000, guid="image"))
        props = {"m_TexEnvs": {"_MainTex": transform},
                 "m_Floats": {"_Surface": 1, "_SrcBlend": 1, "_DstBlend": 10}}
        material = {"properties": props}
        native, proof = window_material(material, uuid)
        profile = native["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
        self.assertEqual(proof, dict(sourceTextureSlot="_MainTex", nativeAlphaMode="BLEND", nativeComposition="alpha",
                                     nativeColorSource="unit-default"))
        self.assertEqual(profile["surface"]["layers"][0]["uv"]["scaleOffset"], [3, 2, .5, -1.25])
        self.assertEqual(native["textures"]["0"]["asset"], uuid)
        props["m_Floats"].update(_Blend=2, _SrcBlend=5, _DstBlend=1)
        _, proof = window_material(material, uuid)
        self.assertEqual(proof["nativeComposition"], "additive")
        props["m_Floats"] = {"_AlphaClip": 1, "_Cutoff": .35}
        transform.update(m_Scale=dict(x=1, y=1), m_Offset=dict(x=0, y=0))
        native, proof = window_material(material, uuid)
        self.assertEqual(proof["nativeAlphaMode"], "MASK")
        self.assertEqual(native["surface"]["materials"][0]["alphaCutoff"], .35)

    def test_untextured_color_stops_produce_a_finite_native_midpoint(self):
        raw = {"properties": {"m_Colors": {"_TopColor": dict(r=1, g=0, b=.5, a=0),
                                          "_BottomColor": dict(r=2, g=1, b=.25, a=0)}}}
        native, proof = window_material(raw, None)
        surface = native["surface"]["materials"][0]["pbrMetallicRoughness"]
        self.assertEqual(surface["baseColorFactor"], [1, .5, .375, 1])
        self.assertEqual(proof["nativeColorSource"], "source-color-stop-midpoint")


if __name__ == "__main__":
    unittest.main()
