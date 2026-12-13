"""Verify independent session state and manifest integrity before launching."""
import json
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from tools.npr_room.launch_room_bundle import launch_command, prepare, sha
from tools.npr_room import launch_room_bundle, pipeline_seed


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

    def test_optional_seed_falls_through_to_normal_launch(self):
        self.spec["defaultSession"] = str(self.output)
        self.save_manifest()
        args = ["launcher", str(self.lock), "--pipeline-seed", str(self.source / "missing.json"),
                "--pipeline-seed-sha256", "1" * 64]
        with patch("sys.argv", args), patch.object(launch_room_bundle.subprocess, "run") as player:
            launch_room_bundle.main()
            player.assert_called_once_with(launch_command(self.spec, self.output, 720),
                                           cwd=self.output, check=True)

    def test_prepare_only_leaves_seed_untouched(self):
        self.spec["defaultSession"] = str(self.output)
        self.save_manifest()
        args = ["launcher", str(self.lock), "--pipeline-seed", "file", "--prepare-only"]
        with patch("sys.argv", args), patch.object(pipeline_seed, "try_install") as prime, \
                patch.object(launch_room_bundle.subprocess, "run") as player:
            launch_room_bundle.main()
            prime.assert_not_called()
            player.assert_not_called()

    def test_endpoint_requires_separate_save_root(self):
        self.spec["defaultSession"] = str(self.output)
        self.save_manifest()
        args = ["launcher", str(self.lock), "--validation-endpoint", "endpoint.json"]
        with patch.dict(os.environ, {"AZURE_STARTUP_TOKEN": "test"}), patch("sys.argv", args), \
                patch("sys.stderr"), self.assertRaises(SystemExit):
            launch_room_bundle.main()
        self.assertFalse(self.output.exists())

    def add(self, source, target, mode="copy"):
        original = self.source / source
        original.write_text(source, encoding="utf-8")
        self.spec["files"].append({"root": "room", "source": source, "target": target,
                                   "mode": mode, "sha256": sha(original)})

    def save_manifest(self):
        self.lock.write_text(json.dumps(self.spec), encoding="utf-8")

    def test_large_manifest_preserves_batch_order_and_checks_reused_session(self):
        for index in range(255):
            self.add(f"item-{index}", f"room/assets/group-{index}.txt")
        self.save_manifest()
        manifest = prepare(self.lock, self.output)
        for item in manifest["files"]:
            self.assertEqual(sha(self.output / item["target"]), item["sha256"])
        self.assertEqual(prepare(self.lock, self.output), manifest)
        (self.source / "item-254").unlink()
        with self.assertRaises(FileNotFoundError):
            prepare(self.lock, self.output)

    def test_large_manifest_rejects_source_escape_before_publication(self):
        source = self.spec["files"][1]
        for index in range(255):
            self.spec["files"].append(dict(source, target=f"room/assets/group-{index}.txt"))
        self.spec["files"][-1]["source"] = "../outside.txt"
        self.save_manifest()
        with self.assertRaisesRegex(ValueError, "relative bundle path"):
            prepare(self.lock, self.output)
        self.assertFalse(self.output.exists())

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

    def test_project_lock_preserves_entry_identity_and_profile(self):
        self.save_manifest()
        manifest = prepare(self.lock, self.output)
        baseline = launch_command(manifest, self.output, 720)
        original = Path(baseline[2])
        stage = self.output / "draft"
        stage.mkdir()
        (stage / original.name).write_bytes(original.read_bytes())
        (stage / "settings.json").write_text("{}", encoding="utf8")
        index = stage / ".project-lock.json"
        data = {"schemaVersion": 1, "manifestSHA256": sha(self.lock),
                "projectSHA256": sha(original), "files": {"settings.json": sha(stage / "settings.json")}}
        index.write_text(json.dumps(data), encoding="utf8")
        digest = sha(index)
        version = stage.rename(self.output / f"room-{digest}")
        command = launch_command(manifest, self.output, 720, project_lock_sha256=digest)
        self.assertEqual(command[2], str(version / original.name))
        self.assertEqual(command[3:], baseline[3:])
        (version / "settings.json").write_text("changed", encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Project file missing or changed"):
            launch_command(manifest, self.output, 720, project_lock_sha256=digest)
        (version / ".project-lock.json").write_text("{}", encoding="utf8")
        with self.assertRaisesRegex(ValueError, "Project lock missing or changed"):
            launch_command(manifest, self.output, 720, project_lock_sha256=digest)
        self.assertEqual(launch_command(manifest, self.output, 720), baseline)

    def test_variant_rejects_other_bundle_and_external_paths(self):
        self.save_manifest()
        manifest = prepare(self.lock, self.output)
        original = self.output / self.spec["project"]
        for binding, files, expected in (
            ("0" * 64, {}, "different bundle"),
            (sha(self.lock), {"../profile/save.json": sha(self.source / "save.json")}, "relative bundle path"),
        ):
            with self.subTest(expected=expected):
                raw = json.dumps({"schemaVersion": 1, "manifestSHA256": binding,
                                  "projectSHA256": sha(original), "files": files}).encode()
                index = self.output / ".staged-lock"
                index.write_bytes(raw)
                digest = sha(index)
                folder = self.output / f"room-{digest}"
                folder.mkdir()
                index.rename(folder / ".project-lock.json")
                (folder / original.name).write_bytes(original.read_bytes())
                with self.assertRaisesRegex(ValueError, expected):
                    launch_command(manifest, self.output, 720, project_lock_sha256=digest)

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
