import unittest

from tools.npr_room.room_window_accumulate import merge_views
from tools.npr_room.room_window_particle_clip import particle_pose, pose_slots


class ParticleWindowTests(unittest.TestCase):
    def test_stable_case_receives_new_renderers(self):
        base = [{"case": 5, "id": "reference-window-5", "nodes": ["snow-floor"]}]
        add = [{"case": 5, "id": "reference-window-5", "nodes": ["snow-powder"]},
               {"case": 1, "id": "reference-window-1", "nodes": ["fish"]}]
        rows = merge_views(base, add)
        self.assertEqual([row["case"] for row in rows], [1, 5])
        self.assertEqual(rows[1]["nodes"], ["snow-floor", "snow-powder"])
        with self.assertRaisesRegex(ValueError, "exclusive"):
            merge_views(base, [{**add[1], "nodes": ["snow-floor"]}])
        with self.assertRaisesRegex(ValueError, "stable"):
            merge_views(base, [{**add[0], "id": "different"}])

    def test_slots_preserve_live_seed_when_animation_reorders(self):
        first, second, third = object(), object(), object()
        pose = pose_slots([{1: first, 2: second}, {2: second, 3: third}, {3: third}])
        self.assertEqual(pose[0], [first, third, third])
        self.assertEqual(pose[1], [second, second, None])

    def test_native_particle_uses_source_position_rotation_and_alpha(self):
        record = (21, 0, 2, 3, 4, .5, 1, 2, 0, .6, 0, .8, 0, 0, 0, 255, 255, 255, 128)
        position, rotation, size, opacity = particle_pose(record, [0, 0, 0], False)
        self.assertEqual(position, (2, 3, -4))
        self.assertEqual(rotation, (0, -.6, 0, .8))
        self.assertEqual(size, (.5, 1, 2))
        self.assertAlmostEqual(opacity, 128/255)


if __name__ == "__main__":
    unittest.main()
