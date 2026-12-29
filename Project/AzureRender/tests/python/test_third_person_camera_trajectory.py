"""Exercise the camera trajectory verifier with a four-frame replay."""

import engine_paths  # Shared tool imports for direct runs and discovery.
import io
import json
import unittest
import zipfile

from test_third_person_camera_occlusion import box
from verify_third_person_camera_occlusion import case


class CameraTrajectoryTests(unittest.TestCase):
    def setUp(self):
        self.archive = zipfile.ZipFile(io.BytesIO(), "w")
        self.addCleanup(self.archive.close)
        self.camera = {
            "id": "camera",
            "components": {
                "azure.third-person-camera": {
                    "data": {"distance": 2.7, "shoulder": 0, "collisionRadius": .12}
                }
            },
        }
        self.eyes = [(-1, 1, 0), (0, 1, 1), (1.2, 1, 0), (1.2, 1, 1)]

    def replay(self, selection, frame_numbers=None):
        if frame_numbers is None:
            frame_numbers = [index + 1 for index in selection]
        frames = [
            {
                "frame": number,
                "camera": self.eyes[index],
                "target": [0, 1, 2.4],
                "cameraObstructed": False,
                "characters": [{"node": "hero", "position": [0, 0, -index / 30]}],
            }
            for index, number in zip(selection, frame_numbers, strict=True)
        ]
        root = f"replay-{len(self.archive.namelist())}/"
        files = {
            "command.json": ["AzurePlayer.exe", "--fixed-frame-step", "--capture-fps", "60"],
            "input.json": {"actions": []},
            "runtime.json": {"fixedSteps": 3, "routeFrames": frames, "replayedActions": 0},
            "game/assets/courtyard.azurelevel": {
                "nodes": [self.camera, box("post", [0, 1, 0], [.1, .1, .1])]
            },
        }
        for name, value in files.items():
            self.archive.writestr(root + name, json.dumps(value))
        return zipfile.Path(self.archive, at=root)

    def test_adjacent_frames_clear_the_post(self):
        metrics = case(self.replay((0, 1, 2, 3)))
        self.assertEqual(metrics["frames"], 4)
        self.assertAlmostEqual(metrics["lowestChordGap"]["chordGapM"], .4456854249)
        self.assertEqual(metrics["chordCrossingFrames"], [])

    def test_rejects_missing_repeated_or_reordered_frames(self):
        for selection, frame_numbers in (
            ((0, 2, 2, 3), [1, 3, 3, 4]),
            ((0, 1, 2, 3), [1, 2, 2, 3]),
            ((0, 1, 2, 3), [1, 2, 4, 5]),
            ((0, 1, 2, 3), [1, 3, 2, 4]),
            ((0, 1, 2, 3), [2, 3, 4, 5]),
        ):
            with self.subTest(frame_numbers=frame_numbers):
                with self.assertRaisesRegex(ValueError, "consecutive replay frame numbers"):
                    case(self.replay(selection, frame_numbers))


if __name__ == "__main__":
    unittest.main()
