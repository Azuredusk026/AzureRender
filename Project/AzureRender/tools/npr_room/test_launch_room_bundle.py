"""Verify independent session state and manifest integrity before launching."""
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from tools.npr_room.launch_room_bundle import launch_command, prepare, sha


class RoomBundleTest(unittest.TestCase):
    def setUp(self):
        workspace = TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        base = Path(workspace.name)
        self.source = base / "source"
        self.source.mkdir()
        self.output = base / "session"
        self.lock = base / "lock.json"
        self.spec = {
            "schemaVersion": 1, "roots": {"room": str(self.source)}, "files": [],
            "player": "runtime/bin/AzurePlayer.exe", "project": "room/project.azureproject",
            "resources": "resources", "profile": "profile",
        }
        self.add("player.exe", self.spec["player"])
        self.add("project", self.spec["project"])
        self.add("save.json", "profile/save.json")
        self.add("song.ogg", "room/assets/music/song.ogg", "link")

    def add(self, source, target, mode="copy"):
        original = self.source / source
        original.write_text(source, encoding="utf-8")
        self.spec["files"].append({"root": "room", "source": source, "target": target,
                                   "mode": mode, "sha256": sha(original)})

    def save_manifest(self):
        self.lock.write_text(json.dumps(self.spec), encoding="utf-8")

    def test_session_keeps_profile_and_shares_only_asset(self):
        self.save_manifest()
        manifest = prepare(self.lock, self.output)
        profile = self.output / "profile/save.json"
        program = self.output / self.spec["player"]
        self.assertFalse(profile.samefile(self.source / "save.json"))
        self.assertFalse(program.samefile(self.source / "player.exe"))
        self.assertTrue((self.output / "room/assets/music/song.ogg").samefile(self.source / "song.ogg"))
        profile.write_text("user progress", encoding="utf-8")
        prepare(self.lock, self.output)
        self.assertEqual(profile.read_text(encoding="utf-8"), "user progress")
        self.assertEqual((self.source / "save.json").read_text(encoding="utf-8"), "save.json")
        self.assertEqual(launch_command(manifest, self.output, 800)[-4:], ["--width", "1280", "--height", "800"])

    def test_rejects_changed_source_and_existing_program(self):
        self.save_manifest()
        media = self.source / "song.ogg"
        media.write_text("changed", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "SHA-256 verification"):
            prepare(self.lock, self.output)
        self.assertFalse(self.output.exists())
        media.write_text("song.ogg", encoding="utf-8")
        prepare(self.lock, self.output)
        (self.output / self.spec["player"]).write_text("changed", encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "launch file differs"):
            prepare(self.lock, self.output)

    def test_pinned_sibling_keeps_bundle_profile_and_rollback_command(self):
        self.save_manifest()
        manifest = prepare(self.lock, self.output)
        baseline = launch_command(manifest, self.output, 720)
        bundled = Path(baseline[0])
        draft = bundled.with_name("draft.exe")
        draft.write_bytes(b"second build")
        digest = sha(draft)
        with self.assertRaisesRegex(ValueError, "missing or changed"):
            launch_command(manifest, self.output, 720, digest)
        with self.assertRaisesRegex(ValueError, "SHA-256"):
            launch_command(manifest, self.output, 720, "../draft.exe")
        candidate = draft.rename(bundled.with_name(f"{bundled.stem}-{digest}.exe"))
        upgraded = launch_command(manifest, self.output, 720, digest.upper())
        self.assertEqual(upgraded, [str(candidate), *baseline[1:]])
        candidate.write_bytes(b"drift")
        with self.assertRaisesRegex(ValueError, "missing or changed"):
            launch_command(manifest, self.output, 720, digest)
        self.assertEqual(launch_command(prepare(self.lock, self.output), self.output, 720), baseline)

    def test_rejects_source_output_and_unsafe_targets(self):
        self.save_manifest()
        with self.assertRaisesRegex(ValueError, "outside the input directories"):
            prepare(self.lock, self.source / "session")
        entry = self.spec["files"][-1]
        for target, message in (("../song.ogg", "relative bundle path"),
                                ("PROFILE/SAVE.JSON", "Repeated bundle path"),
                                ("profile/linked.ogg", "independent copy")):
            with self.subTest(target=target):
                entry["target"] = target
                self.save_manifest()
                with self.assertRaisesRegex(ValueError, message):
                    prepare(self.lock, self.output)


if __name__ == "__main__":
    unittest.main()
