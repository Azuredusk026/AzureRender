"""Check recording provenance and full decode with a generated color chart."""
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

from .launch_room_bundle import sha
from .repack_recording import RUNTIME, decode, repack, verify_source


class RecordingTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.source = self.root / "capture.mp4"
        self.capture = self.root / "capture.json"
        self.release = self.root / "release.json"
        self.out = self.root / "review"
        self.version = {key: str(i) * 64 for i, key in enumerate(RUNTIME, 1)}
        self.release.write_text(json.dumps(self.version), encoding="utf8")

    def record(self):
        receipt = dict(self.version, sourceSHA256=sha(self.source))
        self.capture.write_text(json.dumps(receipt), encoding="utf8")
        return receipt

    def test_unrelated_or_missing_fingerprints(self):
        self.source.write_bytes(b"source")
        capture = self.record()
        for key in RUNTIME:
            with self.subTest(key=key), self.assertRaisesRegex(ValueError, key):
                verify_source(self.source, capture, dict(self.version, **{key: "f" * 64}))
            with self.subTest(missing=key), self.assertRaisesRegex(ValueError, key):
                verify_source(self.source, {k: v for k, v in capture.items() if k != key}, self.version)
            with self.subTest(release=key), self.assertRaisesRegex(ValueError, key):
                verify_source(self.source, capture, {k: v for k, v in self.version.items() if k != key})
        self.source.write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "bytes"):
            repack(self.source, self.capture, self.release, self.out)
        self.assertFalse(self.out.exists())

    def test_repack_and_protect_existing_output(self):
        import imageio_ffmpeg
        ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
        subprocess.run([ffmpeg, "-nostdin", "-v", "error", "-f", "lavfi", "-i",
                        "smptebars=size=320x180:rate=24:duration=1", "-f", "lavfi", "-i",
                        "sine=frequency=440:duration=1", "-c:v", "libx264", "-c:a", "aac",
                        str(self.source)], check=True, timeout=15)
        capture = self.record()
        result = repack(self.source, self.capture, self.release, self.out)
        self.assertEqual(result["output"]["frames"], 24)
        self.assertEqual(result["output"]["extent"], [320, 180])
        self.assertEqual(result["output"]["fps"], 24)
        self.assertEqual(sha(self.out / "review.mp4"), result["outputSHA256"])
        self.assertEqual(result, json.loads((self.out / "receipt.json").read_bytes()))
        with self.assertRaises(FileExistsError):
            repack(self.source, self.capture, self.release, self.out)
        self.assertEqual(sha(self.source), capture["sourceSHA256"])
        failed = self.root / "failed"
        with patch("tools.npr_room.repack_recording.decode",
                   side_effect=[result["source"], dict(result["output"], frames=23)]):
            with self.assertRaisesRegex(ValueError, "frame count"):
                repack(self.source, self.capture, self.release, failed)
        self.assertFalse(failed.exists())
        self.assertEqual(sha(self.source), capture["sourceSHA256"])

    def test_partial_decode_rejected(self):
        with patch("subprocess.run") as invoke:
            invoke.return_value.stdout = b"frame=8\nprogress=continue\n"
            with self.assertRaisesRegex(ValueError, "final decode"):
                decode("ffmpeg", self.source)
