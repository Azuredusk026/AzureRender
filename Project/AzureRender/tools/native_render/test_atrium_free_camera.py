"""Check atrium calibration using an independent constant-density fixture."""
import json
from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from native_render.atrium_free_camera import calibrate, orbit_profile, read_volume, set_follow_rig


class AtriumFreeCameraTests(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.path = Path(self.directory.name) / "sample.azfog"
        self.level = {
            "nodes": [{"id": "camera", "components": {
                "azure.third-person-camera": {"data": {"targetHeight": 1.1, "distance": 4,
                                                      "collisionRadius": 0.14}}}}],
            "viewFog": {
                "schemaVersion": 2, "asset": "fog:/sample.azfog",
                "projection": {"extent": [160, 90], "depthEncoding": [1, 1, .25]},
                "captureView": {"projection": "perspective", "fieldOfViewRadians": 1},
                "analytic": {"height": {"startViewDepth": 14}, "aerial": {"density": .01}},
            },
        }
        # A single centre ray has unit length per metre of view depth.
        self.depth = np.exp2((np.arange(32) + .5) / 8) - 1
        t = np.exp(-.08 * self.depth)
        rgb = (1 - t[:, None]) * [.25, .5, 1]
        data = np.column_stack((rgb, t)).astype("<f2")
        self.path.write_bytes(struct.pack("<8s3I", b"AZFOG001", 1, 1, 32) + data.tobytes())

    def test_medium_and_camera_modes(self):
        volume = read_volume(self.path)
        original = json.dumps(self.level)
        for showcase in (False, True):
            result, metrics = calibrate(self.level, volume, showcase)
            self.assertEqual(json.dumps(self.level), original)
            self.assertEqual(json.loads(json.dumps(result)), result)
            fog = result["viewFog"]
            self.assertIsNone(fog["captureView"])
            self.assertEqual(fog["asset"], "")
            self.assertEqual(fog["schemaVersion"], 3)
            self.assertEqual(fog["analytic"]["aerial"], self.level["viewFog"]["analytic"]["aerial"])
            layer, = fog["analytic"]["height"]["layers"]
            self.assertAlmostEqual(layer["density"], .08, places=4)
            np.testing.assert_allclose(layer["scatteringColor"], [.25, .5, 1], atol=.001)
            self.assertLess(max(metrics["fittedMediumMae"]), .001)
            camera = result["nodes"][0]["components"]["azure.third-person-camera"]["data"]
            self.assertEqual(camera["collisionRadius"], .14)
            self.assertEqual(camera["targetHeight"], 1.1 if showcase else 1.85)
            self.assertEqual(camera.get("response"), None if showcase else 5.0)

    def test_orbit_profile_leaves_original_inputs_and_reflection_strength_intact(self):
        reflection = dict(enabled=True, algorithm="projected", strength=.45, edgeFade=.08)
        self.level["renderSettings"] = dict(screenSpaceReflection=reflection)
        original = json.dumps(self.level)
        result = orbit_profile(self.level, response=8, minimum_pitch=12, edge_fade=.15)
        self.assertEqual(json.dumps(self.level), original)
        camera = result["nodes"][0]["components"]["azure.third-person-camera"]["data"]
        self.assertEqual((camera["response"], camera["minimumPitch"]), (8, 12))
        self.assertEqual(result["renderSettings"]["screenSpaceReflection"], dict(reflection, edgeFade=.15))

    def test_orbit_profile_requires_valid_camera_and_reflections(self):
        for enabled, algorithm, pitch, fade in [(False, "projected", 0, .1), (True, "other", 0, .1),
                                                (True, "projected", 66, .1), (True, "projected", 0, .51)]:
            self.level["renderSettings"] = dict(screenSpaceReflection=dict(enabled=enabled, algorithm=algorithm))
            with self.assertRaises(ValueError):
                orbit_profile(self.level, response=8, minimum_pitch=pitch, edge_fade=fade)

    def test_follow_rig_contract(self):
        rig = {"minimumDistance": 2, "maximumDistance": 6, "collisionRadius": .18,
               "sensitivity": .12, "shoulder": .3, "target": "worker"}
        node = {"id": "follow", "components": {"azure.third-person-camera": {"data": rig}}}
        level = {"nodes": [node, {"id": "worker"}]}
        original = rig.copy()
        for invalid in ({"distance": 1}, {"distance": 7}, {"response": 0},
                        {"target_height": float("nan")}):
            with self.assertRaises(ValueError):
                set_follow_rig(level, **invalid)
        self.assertEqual(rig, original)
        set_follow_rig(level, distance=4, target_height=1.2, response=8)
        self.assertEqual(rig, dict(original, distance=4, targetHeight=1.2, response=8))
        for nodes in ([], [node, node]):
            with self.assertRaises(ValueError):
                set_follow_rig({"nodes": nodes})

    def test_bad_volume_or_projection(self):
        data = self.path.read_bytes()
        for invalid in (data[:8], data[:-1], b"AZFOG002" + data[8:], data[:-2] + b"\0\0"):
            self.path.write_bytes(invalid)
            with self.assertRaises(ValueError):
                read_volume(self.path)
        self.path.write_bytes(data)
        self.level["viewFog"]["schemaVersion"] = 3
        with self.assertRaises(ValueError):
            calibrate(self.level, read_volume(self.path))


if __name__ == "__main__":
    unittest.main()
