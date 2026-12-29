from unittest import TestCase

from tools.npr_room.story_chapters import motion_commands


class MotionCommandTests(TestCase):
    def test_waits_surround_the_original_motion_signals(self):
        source = dict(ID="cue", BodyMotion="14", FacialMotion="12", Arg1=".5", Arg2="3")
        sequence = motion_commands(source, 1228)
        self.assertEqual([step["command"] for step in sequence], ["WaitForSeconds", "ChangeMotion", "WaitForSeconds"])
        self.assertEqual([sequence[0]["seconds"], sequence[2]["seconds"]], [.5, 3])
        self.assertEqual([sequence[1]["bodyMotion"], sequence[1]["faceMotion"]], [14, 12])
        self.assertEqual({step["row"] for step in sequence}, {1228})
        source.update(Arg1="0", Arg2="0")
        self.assertEqual([step["command"] for step in motion_commands(source, 1228)], ["ChangeMotion"])
        source["Arg2"] = "-1"
        with self.assertRaisesRegex(ValueError, "timing"):
            motion_commands(source, 1228)
