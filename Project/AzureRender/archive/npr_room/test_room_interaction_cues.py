import unittest

from tools.npr_room.room_interaction_cues import compact_motion, event_partition, serialize_curve_keys


class RoomInteractionCueTests(unittest.TestCase):
    def test_authored_keys_keep_times_values_and_both_tangents(self):
        keys = [{"time": 0., "value": {"x": -0.0},
                 "inSlope": {"x": .125}, "outSlope": {"x": -.25}, "weightedMode": 0},
                {"time": .0833333358, "value": {"x": 1.25},
                 "inSlope": {"x": 2.}, "outSlope": {"x": 3.}, "weightedMode": 0}]
        result = serialize_curve_keys({"curve": {"m_Curve": keys}}, "x")
        self.assertEqual(repr(result[0]), "[0.0, [-0.0], [0.125], [-0.25]]")
        self.assertEqual(result[1], [.0833333358, [1.25], [2.0], [3.0]])

    def test_compact_motion_preserves_held_keys_and_fast_rotation(self):
        translation = [[1, 2, 0], [1, 2, 0], [1.7, 2, 1.6], [1.9, 2, 3.5], [1.9, 2, 3.5]]
        rotation = [[0, 0, 0], [0, 0, 0], [180.3, 28.2, 0], [359.9, 45.1, 0], [359.9, 45.1, 0]]
        clip = {"times": [0, 1/60, 2/60, 3/60, 4/60], "loop": False,
                "targets": {"actor": {"translation": translation, "rotation": rotation}}}
        packed = compact_motion(clip)["targets"]["actor"]
        alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

        def decode(axis, frame):
            if isinstance(axis, (int, float)):
                return axis
            origin, step, payload, width, first, last = axis
            index = (max(first, min(frame, last)) - first) * width
            code = 0
            for symbol in payload[index:index+width]:
                code = 64 * code + alphabet.index(symbol)
            return origin + step * code

        for name, rows, tolerance in (("translation", translation, .00005), ("rotation", rotation, .015)):
            for frame, expected in enumerate(rows, 1):
                for axis, want in zip(packed[name], expected, strict=True):
                    self.assertAlmostEqual(decode(axis, frame), want, delta=tolerance)
        self.assertLess(len(packed["rotation"][0][2]), len(rotation) * packed["rotation"][0][3])

    def test_source_identity_is_unique_and_unmeasured_binding_stays_distinct(self):
        track = {"clip": 2, "events": [
            {"source": "a", "ordinal": 0, "name": "callback"},
            {"source": "a", "ordinal": 1, "name": "callback"},
            {"source": "a", "ordinal": 2, "name": "desktop"},
        ]}
        classes = {"callback": "bound", "desktop": "desktop-no-effect"}
        rows, totals = event_partition([track], classes, {("a", 0)})
        self.assertEqual(len(rows), 3)
        self.assertEqual(totals, {"effect-confirmed": 1, "bound-effect-unverified": 1, "desktop-no-effect": 1})
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            event_partition([track, track], classes, set())
        with self.assertRaisesRegex(ValueError, "identify"):
            event_partition([track], classes, {("missing", 0)})
