"""Offline regression cases for the courtyard's physical follow camera."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import unittest

from verify_third_person_grounding import verify_camera


class CameraChecks(unittest.TestCase):
    def setUp(self):
        self.actor = {"centerOffset": .9, "halfHeight": .6, "radius": .3}
        self.frames = []
        for i in range(430):
            blocked = 190 <= i < 210
            self.frames.append({
                "characters": [{"node": "hero", "position": [i, 0, 0]}],
                "target": [i, 1, 0], "camera": [i, 1, .32 if blocked else 5.5],
                "cameraObstructed": blocked,
            })

    def test_moving_pivot_and_cap(self):
        self.frames[0]["camera"] = [0, 1.85, 0]
        result = verify_camera(self.frames, self.actor)
        self.assertAlmostEqual(result["minimumCapsuleClearanceM"], .02)
        self.assertAlmostEqual(result["recoveredFrame231M"], 5.5)

    def test_custom_radius(self):
        self.actor["radius"] = .35
        with self.assertRaisesRegex(AssertionError, "capsule"):
            verify_camera(self.frames, self.actor)

    def test_custom_half_height_and_offset(self):
        self.frames[0]["camera"] = [0, 1.85, 0]
        for name in ("halfHeight", "centerOffset"):
            with self.subTest(name=name), self.assertRaisesRegex(AssertionError, "capsule"):
                verify_camera(self.frames, {**self.actor, name: self.actor[name] + .2})

    def test_swept_chord(self):
        self.frames[199]["camera"][2] = -.32
        with self.assertRaisesRegex(AssertionError, "capsule"):
            verify_camera(self.frames, self.actor)

    def test_obstruction_must_coincide_with_retraction(self):
        for frame in self.frames[190:210]:
            frame["cameraObstructed"] = False
        with self.assertRaisesRegex(AssertionError, "obstruct"):
            verify_camera(self.frames, self.actor)
        self.frames[196].update(cameraObstructed=True, camera=[196, 1, 5.5])
        with self.assertRaisesRegex(AssertionError, "retract"):
            verify_camera(self.frames, self.actor)

    def test_restore_distance_and_visibility(self):
        for z, blocked in ((5.35, False), (5.5, True)):
            self.frames[230].update(cameraObstructed=blocked, camera=[230, 1, z])
            with self.subTest(z=z), self.assertRaisesRegex(AssertionError, "recover"):
                verify_camera(self.frames, self.actor)


if __name__ == "__main__":
    unittest.main()
