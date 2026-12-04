import gzip
from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory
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


class BodySampleChunks(unittest.TestCase):
    def setUp(self):
        self.temporary = TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.source = {"a": {"rate": 30, "seconds": 1}, "b": {"rate": 60, "seconds": 1}}
        self.path = self.root / "samples.chunks.json"
        self.index = {"schemaVersion": 1, "version": "fixture", "frameLimit": 61, "chunks": []}
        for name, rate in (("a", 30), ("b", 60)):
            batch = self.root / f"{name}.json.gz"
            batch.write_bytes(gzip.compress(json.dumps(
                {"version": "fixture", "clips": [sampled(name, rate, range(rate + 1))]}
            ).encode("utf-8")))
            self.index["chunks"].append({"file": batch.name, "clips": [name], "frames": rate + 1,
                                         "bytes": batch.stat().st_size,
                                         "sha256": sha256(batch.read_bytes()).hexdigest()})

    def read_chunks(self):
        from tools.npr_room.room_body_clips import sample_batches
        self.path.write_text(json.dumps(self.index), encoding="utf-8")
        return list(sample_batches(self.path, self.source, "fixture"))

    def test_yields_each_shard_with_its_original_clip_cadence(self):
        chunks = self.read_chunks()
        self.assertEqual([proof["file"] for proof, _ in chunks], ["a.json.gz", "b.json.gz"])
        self.assertEqual([(clips[0]["name"], len(clips[0]["frames"])) for _, clips in chunks],
                         [("a", 31), ("b", 61)])

    def test_validates_exact_bytes_and_rejects_an_incomplete_index(self):
        self.index["chunks"][1]["sha256"] = "0" * 64
        with self.assertRaisesRegex(ValueError, "Changed body sample chunk"):
            self.read_chunks()
        self.index["chunks"].pop()
        with self.assertRaisesRegex(ValueError, "chunks are incomplete"):
            self.read_chunks()

    def test_rejects_a_decoded_shard_over_its_frame_limit(self):
        self.index["frameLimit"] = 60
        with self.assertRaisesRegex(ValueError, "chunk order or size"):
            self.read_chunks()


if __name__ == "__main__":
    unittest.main()
