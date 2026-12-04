from pathlib import Path
import struct
from tempfile import TemporaryDirectory
import unittest

from tools.npr_room.room_window_accumulate import merge_views
from tools.npr_room.room_window_particle_clip import RECORD, particle_pose, pose_slots, read_samples


class ParticleWindowTests(unittest.TestCase):
    def test_extended_source_sampling_is_explicitly_bounded(self):
        particle = RECORD.pack(1, 0, *([0.0] * 13), 255, 255, 255, 255)
        with TemporaryDirectory() as directory:
            source = Path(directory) / "source.bin"
            source.write_bytes(struct.pack("<IIfIiiii", 0x32525041, 1, .1, 1, 42, 0, 130, 129)
                               + particle * 129)
            with self.assertRaisesRegex(ValueError, "frame size"):
                read_samples(source)
            _, rows = read_samples(source, max_retained=130)
            self.assertEqual(rows[42]["sourceCounts"], [130])
            self.assertEqual(len(rows[42]["frames"][0]), 129)
            for limit in (128.5, 4097):
                with self.subTest(limit=limit), self.assertRaisesRegex(ValueError, "retention"):
                    read_samples(source, max_retained=limit)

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
