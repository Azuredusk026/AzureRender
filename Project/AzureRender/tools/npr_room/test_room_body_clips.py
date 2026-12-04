import unittest

from tools.npr_room.room_body_clips import verified_samples


def sampled(name, rate, frames):
    return {"name": name, "human": True, "rate": rate, "length": 1.0,
            "frames": [{"time": index / rate} for index in frames]}


class BodyClipCadence(unittest.TestCase):
    def setUp(self):
        self.records = {"thirty": {"rate": 30, "seconds": 1}, "sixty": {"rate": 60, "seconds": 1}}
        self.document = {"version": "fixture", "clips": [
            sampled("thirty", 30, range(31)), sampled("sixty", 60, range(61)),
        ]}

    def test_uses_each_source_rate_and_preserves_both_endpoints(self):
        clips = verified_samples(self.document, self.records, "fixture")
        self.assertEqual([len(clip["frames"]) for clip in clips], [31, 61])
        self.assertEqual([clip["frames"][-1]["time"] for clip in clips], [1, 1])

    def test_does_not_accept_a_missing_intermediate_source_sample(self):
        self.document["clips"][1]["frames"].pop(12)
        with self.assertRaisesRegex(ValueError, "sample cadence"):
            verified_samples(self.document, self.records, "fixture")


if __name__ == "__main__":
    unittest.main()
