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


class BodySourceAliases(unittest.TestCase):
    def test_same_serialized_name_preserves_two_source_identities(self):
        from tools.npr_room.room_body_clips import source_clips

        with TemporaryDirectory() as directory:
            root = Path(directory)
            animation_dir = root / "Assets/AnimationClip"
            animation_dir.mkdir(parents=True)
            controller = root / "controller"
            controller.write_bytes(b"fixture")
            index = {"source": "controller", "sourceSHA256": sha256(b"fixture").hexdigest(),
                     "states": {}, "externalAssets": {}}
            rows = []
            for i, label in enumerate(("shared", "shared_0"), 1):
                identity = str(i)
                guid = str(i) * 32
                asset = animation_dir / (label + ".anim")
                asset.write_text(
                    "--- !u!74 &7400000\nAnimationClip:\n  m_Name: shared\n  m_SampleRate: 30\n"
                    "  m_AnimationClipSettings: {m_StartTime: 0, m_StopTime: 1, m_LoopTime: 0}\n"
                    "  m_Events: []\n", encoding="utf-8")
                asset.with_suffix(".anim.meta").write_text("guid: " + guid + "\n", encoding="utf-8")
                index["states"][identity] = {"m_Motion": {"fileID": 7400000, "guid": guid}}
                index["externalAssets"][guid] = [asset.relative_to(root).as_posix()]
                rows.append({"id": identity, "clipReference": guid, "bodyNativeAssembly": {"status": "clip-pending"}})
            assembly = {"layers": {"Base Layer": rows}}
            result = source_clips(root, index, assembly, ["1", "2"])
            reserved = source_clips(root, index, assembly, ["1", "2"], reserved_labels=("shared",))
            alias = "shared-" + "1" * 32
            self.assertEqual(list(reserved), [alias, "shared_0"])
            self.assertEqual(reserved[alias], result["shared"])

        self.assertEqual(list(result), ["shared", "shared_0"])
        self.assertEqual([row["sourceClipName"] for row in result.values()], ["shared", "shared"])
        self.assertEqual([row["guid"] for row in result.values()], ["1" * 32, "2" * 32])

    def test_rejects_an_unrelated_imported_name_for_an_alias(self):
        clips = {"version": "fixture", "clips": [sampled("shared_0", 30, range(31))]}
        clips["clips"][0]["sourceName"] = "unrelated"
        sources = {"shared_0": {"rate": 30, "seconds": 1, "sourceClipName": "shared"}}
        with self.assertRaisesRegex(ValueError, "Changed imported clip name"):
            verified_samples(clips, sources, "fixture")


class BodyClipProjection(unittest.TestCase):
    def test_metadata_and_face_projection_match_the_full_serialized_clip(self):
        from tools.npr_room.room_body_clips import read_body_clip
        from tools.npr_room.skinned_mesh_export import UnityScene

        with TemporaryDirectory() as directory:
            asset = Path(directory) / "fixture.anim"
            asset.write_text("""--- !u!74 &7400000
AnimationClip:
  m_Name: fixture
  m_FloatCurves:
  - serializedVersion: 2
    curve: {m_Curve: [{time: 0, value: 1}]}
    attribute: muscle
    path: Character
  - serializedVersion: 2
    curve: {m_Curve: [{time: 0, value: 20}]}
    attribute: "blendShape.face"
    path: Character/Face
  m_SampleRate: 60
  m_ClipBindingConstant: {genericBindings: []}
  m_AnimationClipSettings: {m_StartTime: 0, m_StopTime: 1, m_LoopTime: 0}
  m_Events: [{functionName: TestEvent, time: 0.5}]
""", encoding="utf-8")
            original = UnityScene(asset).read(7400000)
            metadata = read_body_clip(asset)
            face = read_body_clip(asset, face=True)
        self.assertEqual(metadata, {k: original[k] for k in
                         ("m_Name", "m_SampleRate", "m_AnimationClipSettings", "m_Events")})
        self.assertEqual(face["m_FloatCurves"], original["m_FloatCurves"][1:])
        self.assertEqual(face["m_ClipBindingConstant"], original["m_ClipBindingConstant"])

    def test_legacy_compressed_bundle_preserves_both_rates(self):
        from tools.npr_room.room_body_clips import sample_batches

        with TemporaryDirectory() as directory:
            data = {"version": "fixture", "clips": [sampled("a", 30, range(31)), sampled("b", 60, range(61))]}
            raw = Path(directory) / "legacy.json.gz"
            raw.write_bytes(gzip.compress(json.dumps(data).encode("utf-8")))
            records = {"a": {"rate": 30, "seconds": 1}, "b": {"rate": 60, "seconds": 1}}
            rows = list(sample_batches(raw, records, "fixture"))
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0][1], data["clips"])


if __name__ == "__main__":
    unittest.main()
