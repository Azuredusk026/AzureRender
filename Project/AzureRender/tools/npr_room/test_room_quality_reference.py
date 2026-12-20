"""Check separation between project configuration, camera intent and observed render targets."""

import json
import unittest

from .room_quality_reference import camera_component, camera_observations, camera_series, profile_details


ROW = ("[REFERENCE_SKY] t=1.25 | camera=MainCamera forward=(0,0,1) | camera.URP.renderType=Base"
       " | camera.URP.antialiasing=FastApproximateAntialiasing | camera.URP.renderPostProcessing=True"
       " | _CameraDepthTexture=d size=1024x768 | _CameraOpaqueTexture=c size=512x384")
BASE = ("  m_CascadeBorder: 0.3\n  m_OpaqueDownsampling: 1\n  m_SoftShadowQuality: 3\n"
        "  m_AdditionalLightsCookieResolution: 256\n  m_AdditionalLightsCookieFormat: 0\n")
QUALITY = "    antiAliasing: 0\n"


class RoomQualityReferenceTests(unittest.TestCase):
    def test_camera_logs_are_deduplicated(self):
        sample = "unrelated\n" + ROW + "\r\n" + ROW.replace("1.25", "1.5") + "\n"
        record = camera_series([sample, sample.replace("\r\n", "\n").replace("unrelated", "different")])
        self.assertEqual((record["copies"], record["records"]), (2, 2))
        self.assertEqual(record["depthSize"], [1024, 768])
        self.assertEqual(record["opaqueSize"], [512, 384])
        for field in ("colorAttachmentSamples", "tier", "scalePercent", "frameGpuMilliseconds"):
            self.assertIsNone(record[field])

    def test_mixed_or_empty_series_rejected(self):
        self.assertRaises(ValueError, camera_series, [])
        self.assertRaises(ValueError, camera_series, [ROW, ROW.replace("1.25", "1.75")])
        self.assertRaises(ValueError, camera_observations, ROW + "\n" + ROW.replace("512x384", "1024x768"))

    def test_reject_wrong_camera_missing_post_and_ambiguous_fields(self):
        for row in ("", ROW.replace("MainCamera", "Other"), ROW.replace("Base", "Overlay"),
                    ROW.replace("True", "False"), ROW.replace("FastApproximateAntialiasing", "None"),
                    ROW.replace("512x384", "0x1"), ROW.replace("size=", "size:"),
                    ROW + " | camera.URP.renderPostProcessing=True"):
            with self.subTest(row=row):
                self.assertRaises(ValueError, camera_observations, row)

    def test_permitted_msaa_is_not_an_observed_sample_count(self):
        camera = dict(typeName="UnityEngine.Camera", properties=dict(allowMSAA=True))
        extra = dict(typeName="UnityEngine.Rendering.Universal.UniversalAdditionalCameraData",
                     properties=dict(renderPostProcessing=True, antialiasing=1))

        def envelope(parts):
            data = dict(gameObjectName="MainCamera", components=parts)
            return [dict(mimeType="text/plain", text=json.dumps(dict(success=True, data=data)))]

        observation = camera_component(envelope([camera, extra]))
        self.assertTrue(observation["allowMSAA"])
        self.assertIsNone(observation["colorAttachmentSamples"])
        self.assertRaises(ValueError, camera_component, envelope([camera, camera, extra]))
        self.assertRaises(ValueError, camera_component, envelope([extra]))
        camera["properties"]["allowMSAA"] = 1
        self.assertRaises(ValueError, camera_component, envelope([camera, extra]))

    def test_only_active_splits(self):
        options = BASE + "  m_Cascade2Split: 0.45\n  m_Cascade4Split: {x: 0.1, y: 0.2, z: 0.5}\n"
        for count, splits in ((1, []), (2, [0.45]), (4, [0.1, 0.2, 0.5])):
            profile = profile_details(options + f"  m_ShadowCascadeCount: {count}\n", QUALITY)
            self.assertEqual(profile["cascadeFractions"], splits)
            self.assertEqual(profile["genericAntialiasing"], 0)

    def test_missing_ambiguous_and_invalid_splits(self):
        for values in ("", "  m_ShadowCascadeCount: 2\n", "  m_ShadowCascadeCount: 3\n",
                       "  m_ShadowCascadeCount: 2\n  m_Cascade2Split: 1\n",
                       "  m_ShadowCascadeCount: 2\n  m_Cascade2Split: 0.2\n  m_Cascade2Split: 0.4\n",
                       "  m_ShadowCascadeCount: 4\n  m_Cascade4Split: {x: 0.1, y: 0.1, z: 0.45}\n"):
            with self.subTest(values=values):
                self.assertRaises(ValueError, profile_details, BASE + values, QUALITY)
