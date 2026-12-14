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

    def test_relocated_pair_uses_local_inputs_without_rewriting_lock(self):
        inputs = self.lock.parent / "inputs"
        inputs.mkdir()
        self.spec["roots"]["paired"] = str(self.source / "retired")
        self.spec["defaultSession"] = str(self.source / "old-session")
        player = self.spec["files"][0]
        player["root"] = "paired"
        (inputs / player["source"]).write_bytes((self.source / player["source"]).read_bytes())
        self.save_manifest()
        original = self.lock.read_bytes()
        manifest = launch_room_bundle.bundle_manifest(self.lock)
        self.assertEqual(Path(manifest["defaultSession"]), self.output)
        self.assertEqual(Path(manifest["roots"]["paired"]), inputs)
        with patch("sys.argv", ["launcher", str(self.lock), "--prepare-only"]):
            launch_room_bundle.main()
        self.assertEqual((self.output / player["target"]).read_bytes(), b"player.exe")
        self.assertEqual(self.lock.read_bytes(), original)

    def test_missing_local_pair_never_opens_the_capture_session(self):
        self.spec["roots"]["paired"] = str(self.source)
        self.spec["defaultSession"] = str(self.output)
        self.save_manifest()
        with self.assertRaisesRegex(ValueError, "Missing paired resource root"):
            launch_room_bundle.bundle_manifest(self.lock)
        self.assertFalse(self.output.exists())

    def test_local_inputs_require_paired_manifest_and_verified_bytes(self):
        inputs = self.lock.parent / "inputs"
        inputs.mkdir()
        self.save_manifest()
        self.assertEqual(launch_room_bundle.bundle_manifest(self.lock), self.spec)
        self.spec["roots"]["paired"] = str(self.source)
        self.spec["files"][0]["root"] = "paired"
        (inputs / "player.exe").write_bytes(b"wrong")
        self.save_manifest()
        with self.assertRaisesRegex(ValueError, "SHA-256 verification"):
            launch_room_bundle.prepare(self.lock, self.output)
        self.assertFalse(self.output.exists())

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

    def test_default_profile_reuses_only_the_same_project_outside_probes(self):
        self.spec["defaultSession"] = str(self.output)
        self.save_manifest()
        previous = self.output.parent / "prior"
        prepare(self.lock, previous)
        saved = previous / "profile/save.json"
        saved.write_text("existing progress", encoding="utf8")
        args = ["launcher", str(self.lock), "--default-save-session", str(previous)]
        with patch("sys.argv", args), patch.object(launch_room_bundle.subprocess, "run") as player:
            launch_room_bundle.main()
            self.assertEqual(Path(player.call_args.args[0][6]), saved.parent)
        probe = self.output.parent / "probe"
        isolated = args + ["--output", str(probe), "--validation-endpoint", str(probe / "endpoint.json")]
        with patch.dict(os.environ, {"AZURE_STARTUP_TOKEN": "test"}), patch("sys.argv", isolated), \
                patch.object(launch_room_bundle.subprocess, "run") as player:
            launch_room_bundle.main()
            self.assertEqual(Path(player.call_args.args[0][6]), probe / "profile")
        self.assertEqual(saved.read_text(encoding="utf8"), "existing progress")
        self.assertFalse(saved.samefile(probe / "profile/save.json"))
        (previous / self.spec["project"]).write_text("different", encoding="utf8")
        with patch("sys.argv", args), self.assertRaisesRegex(ValueError, "same project"):
            launch_room_bundle.main()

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

    def test_grouped_resolution_preserves_interleaved_sources_and_follows_links(self):
        directory = self.lock.parent / "other"
        directory.mkdir()
        outside = directory / "file"
        outside.touch()
        alias = self.source / "alias"
        if os.name == "nt":
            import _winapi
            _winapi.CreateJunction(str(directory), str(alias))
        else:
            alias.symlink_to(directory, target_is_directory=True)
        link = alias / outside.name
        player = self.source / "player.exe"
        self.assertEqual(launch_room_bundle.resolve_sources([player, link] * 128),
                         [player.resolve(), outside.resolve()] * 128)
        self.spec["files"].extend(dict(self.spec["files"][0], source="alias/file",
                                       target=f"room/assets/item-{i}") for i in range(256))
        self.save_manifest()
        with self.assertRaisesRegex(ValueError, "escapes its bundle root"):
            prepare(self.lock, self.output)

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


    def test_relative_locked_project_and_parallel_verification(self):
        self.save_manifest()
        prepare(self.lock, self.output)
        original = self.output / self.spec["project"]
        variant = self.output / "variant"
        variant.mkdir()
        (variant / original.name).write_bytes(original.read_bytes())
        files = {}
        for number in range(259):
            item = variant / str(number)
            item.write_text(str(number), encoding="ascii")
            files[item.name] = sha(item)
        index = variant / ".project-lock.json"
        index.write_text(json.dumps(dict(schemaVersion=1, manifestSHA256=sha(self.lock),
                                         projectSHA256=sha(original), files=files)), encoding="utf8")
        digest = sha(index)
        variant = variant.rename(self.output / ("room-" + digest))
        from contextlib import chdir
        with chdir(self.output.parent):
            for mode in ("0", "1"):
                with self.subTest(mode=mode), patch.dict(os.environ, AZURERENDER_PARALLEL_VERIFY=mode):
                    output = Path("session")
                    selected = launch_room_bundle.selected_project(self.spec, output, digest)
                    self.assertEqual(selected, output / variant.name / original.name)
                    modified = variant / "258"
                    modified.write_text("285", encoding="ascii")
                    with self.assertRaisesRegex(ValueError, "missing or changed"):
                        launch_room_bundle.selected_project(self.spec, output, digest)
                    modified.write_text("258", encoding="ascii")

    def test_runtime_fingerprints_and_redirects(self):
        entries = {}
        for number in range(257):
            path = self.source / str(number)
            path.write_text(str(number), encoding="ascii")
            entries[path.name] = sha(path)
        target = self.source.parent / "outside"
        target.mkdir()
        (target / "file").write_bytes(b"ok")
        link = self.source / "alias"
        if os.name == "nt":
            import _winapi
            _winapi.CreateJunction(str(target), str(link))
        else:
            link.symlink_to(target, target_is_directory=True)
        for mode in ("0", "1"):
            with self.subTest(mode=mode), patch.dict(os.environ, AZURERENDER_PARALLEL_VERIFY=mode):
                pipeline_seed.check_files(self.source, entries)
                path.write_text("287", encoding="ascii")
                with self.assertRaisesRegex(ValueError, "Runtime input mismatch"):
                    pipeline_seed.check_files(self.source, entries)
                path.write_text("256", encoding="ascii")
                with self.assertRaisesRegex(ValueError, "Runtime input mismatch"):
                    pipeline_seed.check_files(self.source, {**entries, "alias/file": sha(target / "file")})


if __name__ == "__main__":
    unittest.main()
