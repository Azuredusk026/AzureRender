from pathlib import Path
import struct
import tempfile
import unittest

import numpy as np

from tools.npr_room.room_window_actor_clip import continuous_quaternions, read_actor_samples
from tools.npr_room.room_window_formal import select_background, window_rules


class WindowActorTests(unittest.TestCase):
    def test_quaternion_route_stays_continuous_across_source_sign_change(self):
        product = continuous_quaternions([[0, 0, 0, 2], [0, 0, 0, -2], [0, 1, 0, 1]])
        np.testing.assert_allclose(product[:2], [[0, 0, 0, 1], [0, 0, 0, 1]])
        np.testing.assert_allclose(np.linalg.norm(product, axis=1), [1, 1, 1], atol=1e-7)

    def test_original_renderer_visibility_is_a_separate_sample_channel(self):
        with tempfile.TemporaryDirectory() as temp:
            samples = Path(temp)/"samples.bin"
            head = struct.pack("<I4ii?", 0x41524333, 1, 9, 2, 1, 7142, True)
            first = struct.pack("<12f", 0, 1, 2, 3, 0, 0, 0, 1, 1, 1, 1, 0)
            second = struct.pack("<12f", 1, 4, 5, 6, 0, 0, 0, 1, 1, 1, 1, 1)
            samples.write_bytes(head + first + second)
            times, tracks = read_actor_samples(samples)[9]
            self.assertEqual(times, [0, 1])
            self.assertEqual(tracks[7142][1], [0, 1])
            self.assertEqual(tracks[7142][0][1][:3], (4, 5, 6))


class WindowFormalTests(unittest.TestCase):
    def test_stable_scene_rules_preserve_purchase_price_and_expiry(self):
        names = {case: f"scene{case}" for case in range(29)}
        catalogue = {label: {"policy": "always"} for label in names.values()}
        catalogue["scene20"] = {"policy": "purchase", "cost": 14000}
        catalogue["scene22"] = {"policy": "scenario", "scenario": "event", "expires": "20260228235959"}
        catalogue["scene13"] = {"policy": "scenario", "scenario": "night"}
        rules = window_rules(names, catalogue)
        self.assertEqual(rules["reference-window-20"], ["purchase", 14000, "", "scene20"])
        self.assertEqual(rules["reference-window-22"], ["scenario", "event", "20260228235959", "scene22"])
        script = select_background("function init() end\nfunction update() end\n", rules)
        self.assertIn('["reference-window-13"]="night"', script)
        self.assertIn('self:read_save("room-unlocks")', script)
        with self.assertRaisesRegex(ValueError, "29"):
            window_rules({0: names[0]}, catalogue)


if __name__ == "__main__":
    unittest.main()
