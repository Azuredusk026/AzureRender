from io import BytesIO
import unittest

from PIL import Image

from tools.npr_room.room_night_style import soft_band
from tools.npr_room.toon_response import angular_steps


class AngularStepsTests(unittest.TestCase):
    def test_single_transition_matches_linear_lookup(self):
        colors = [[10, 20, 30], [255, 244, 233]]
        self.assertEqual(angular_steps(colors, [(.51, .12)]), soft_band(.51, .12, *colors))

    def test_multiple_edges_preserve_channel_plateaus(self):
        colors = [[0, 0, 2], [2, 11, 1], [132, 58, 15], [220, 180, 20]]
        data = angular_steps(colors, [(.2, .04), (.5, .1), (.75, .1)])
        with Image.open(BytesIO(data)) as row:
            for x, color in zip((0, 80, 158, 255), colors, strict=True):
                self.assertEqual(row.getpixel((x, 0)), (*color, 255))

    def test_invalid_edges(self):
        for steps in ([], [(.5, .3), (.7, .2)], [(.5, .1), (.3, .1)],
                      [(.9, .5)], [(float("nan"), .02)], [(.2, False)]):
            with self.assertRaises(ValueError):
                angular_steps([[0]*3]*(len(steps)+1), steps)
