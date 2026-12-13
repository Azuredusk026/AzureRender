"""Exercise the local publication contract using temporary data only."""
import os
import struct
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from . import publish_room as pub
from . import pipeline_seed as seed


class PublicationTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.base = Path(work.name).resolve()
        self.live = self.base / "live"
        self.archive = self.base / "rollback"
        for folder in (self.live, self.archive / "old", self.archive / "new"):
            (folder / "demos").mkdir(parents=True)
            for item in pub.FILES:
                (folder / item).write_text(("new" if folder.name == "new" else "old") + item)
        self.old, self.new = [pub.hashes(self.archive / k) for k in ("old", "new")]
        pub.write(self.archive / "versions.json", dict(old=self.old, new=self.new, live=str(self.live)))

    def test_publish_and_recover(self):
        pub.exchange(self.live, self.archive)
        self.assertEqual(pub.hashes(self.live), self.new)
        pub.exchange(self.live, self.archive, True)
        self.assertEqual(pub.hashes(self.live), self.old)

    def test_changed_original(self):
        (self.live / pub.LINK).write_bytes(b"manual change")
        current = pub.hashes(self.live)
        with self.assertRaisesRegex(ValueError, "Concurrent"):
            pub.exchange(self.live, self.archive)
        self.assertEqual(pub.hashes(self.live), current)

    def test_restore_interrupted_switch(self):
        (self.live / pub.MOVIE).write_bytes((self.archive / "new" / pub.MOVIE).read_bytes())
        pub.exchange(self.live, self.archive, True)
        self.assertEqual(pub.hashes(self.live), self.old)

    def test_rollback_on_last_file_error(self):
        replace = os.replace

        def fail(source, target):
            if target.name == pub.LINK:
                raise PermissionError("in use")
            replace(source, target)

        with patch.object(pub.os, "replace", side_effect=fail), self.assertRaises(PermissionError):
            pub.exchange(self.live, self.archive)
        self.assertEqual(pub.hashes(self.live), self.old)

    def test_archive_corruption(self):
        (self.archive / "old" / pub.REPORT).write_bytes(b"changed")
        with self.assertRaisesRegex(ValueError, "Backup"):
            pub.exchange(self.live, self.archive)
        self.assertEqual(pub.hashes(self.live), self.old)

    def test_capture_mismatch_before_decode(self):
        source = self.live / pub.MOVIE
        spec = {k: "0" * 64 for k in pub.RUNTIME}
        receipt = self.base / "receipt.json"
        pub.write(receipt, dict(spec, sourceSHA256=pub.sha(source), playerSHA256="1" * 64))
        with self.assertRaisesRegex(ValueError, "playerSHA256"):
            pub.import_movie(spec, source, receipt, self.base / "review")

    def seed_inputs(self):
        device = dict(vendor_id=1, device_id=2, driver_version=3)
        uuid = bytes(range(16))
        cache = self.base / f"vk1-1-2-3-{uuid.hex()}-0000000000000004.azpc"
        payload = struct.pack("<IIII16s", 32, 1, 1, 2, uuid)
        checksum = 14695981039346656037
        for value in payload:
            checksum = ((checksum ^ value) * 1099511628211) % (2**64)
        cache.write_bytes(struct.pack("<8sIII16sQQ", b"AZVKPC01", 1, 2, 3, uuid, len(payload), checksum) + payload)
        project = self.base / "room"
        (project / "assets").mkdir(parents=True)
        (project / ".project-lock.json").write_text("lock")
        (project / "assets/room.azurelevel").write_text("level")
        spec = dict(playerSHA256="a" * 64, projectLockSHA256=pub.sha(project / ".project-lock.json"),
                    levelSHA256=pub.sha(project / "assets/room.azurelevel"), assetDigest="b" * 64,
                    manifestSHA256="c" * 64, markerSHA256="d" * 64, resourceDigest="e" * 64, dlls={})
        receipt = dict(spec, device=device, profile=4, sha256=pub.sha(cache))
        return project, cache, receipt, spec, device

    def test_prepared_cache_and_rollback(self):
        args = self.seed_inputs()
        installed = pub.install_seed(*args)
        self.assertEqual(pub.sha(installed), pub.sha(args[1]))
        with self.assertRaisesRegex(ValueError, "protected"):
            pub.install_seed(*args)
        pub.undo_seed(args[0], args[2])
        self.assertFalse((args[0] / ".azure").exists())

    def automatic_inputs(self):
        project, cache, receipt, spec, device = self.seed_inputs()
        player = self.base / "bin/player.exe"
        player.parent.mkdir()
        player.write_bytes(b"player")
        entry = project / "scene.azureproject"
        entry.write_text("settings")
        shaders = self.base / "shaders"
        shaders.mkdir()
        (shaders / "surface.spv").write_bytes(b"program")
        (player.parent / "runtime.dll").write_bytes(b"abi")
        manifest = self.base / "manifest"
        manifest.write_bytes(b"package")
        policy = self.base / "autoload.json"
        pub.write(policy, dict(receipt, schemaVersion=1, playerSHA256=pub.sha(player),
                  manifestSHA256=pub.sha(manifest), projectSHA256=pub.sha(entry),
                  projectFiles={".project-lock.json": spec["projectLockSHA256"],
                                "assets/room.azurelevel": spec["levelSHA256"]},
                  runtimeFiles={"bin/runtime.dll": pub.sha(player.parent / "runtime.dll")},
                  shaderSHA256=seed.shader_tree(shaders), file=cache.name))
        self.device = (1, 2, 3, bytes(range(16)).hex())
        return dict(policy=policy, digest=pub.sha(policy), player=player, project=entry,
                    shaders=shaders, manifest=manifest)

    def test_first_launch_and_already_used(self):
        args = self.automatic_inputs()
        with patch.object(seed, "vulkan_devices", return_value={self.device}) as query:
            self.assertEqual(seed.try_install(**args)[0], "installed")
            file, = args["project"].parent.glob(".azure/cache/vulkan/*.azpc")
            file.write_bytes(b"user cache")
            self.assertEqual(seed.try_install(**args)[0], "existing")
            self.assertEqual(query.call_count, 1)
            self.assertEqual(file.read_bytes(), b"user cache")

    def test_decline_wrong_hardware_or_unavailable_driver(self):
        args = self.automatic_inputs()
        for key in range(4):
            other = list(self.device)
            other[key] = None
            with patch.object(seed, "vulkan_devices", return_value={tuple(other)}):
                self.assertEqual(seed.try_install(**args)[0], "skipped")
        with patch.object(seed, "vulkan_devices", side_effect=OSError("unavailable")):
            self.assertEqual(seed.try_install(**args)[0], "skipped")
        self.assertFalse((args["project"].parent / ".azure").exists())

    def test_decline_changed_data_and_failed_copy(self):
        args = self.automatic_inputs()
        root = args["project"].parent
        with patch.object(seed, "vulkan_devices", return_value={self.device}):
            for path in (args["policy"], args["manifest"], args["player"], args["project"],
                         args["player"].parent / "runtime.dll", root / ".project-lock.json",
                         root / "assets/room.azurelevel", args["shaders"] / "surface.spv",
                         next(self.base.glob("*.azpc"))):
                with self.subTest(path=path.name):
                    old = path.read_bytes()
                    path.write_bytes(old + b"x")
                    self.assertEqual(seed.try_install(**args)[0], "skipped")
                    path.write_bytes(old)
            with patch.object(seed.shutil, "copyfile", side_effect=PermissionError("in use")):
                self.assertEqual(seed.try_install(**args)[0], "skipped")
            args["policy"].unlink()
            self.assertEqual(seed.try_install(**args)[0], "skipped")
        self.assertFalse((root / ".azure").exists())

    def test_used_cache_protected(self):
        args = self.seed_inputs()
        output = pub.install_seed(*args)
        (output.parent / ".pool.lock").touch()
        with self.assertRaisesRegex(ValueError, "already been used"):
            pub.undo_seed(args[0], args[2])
        self.assertTrue(output.exists())

    def test_cache_rejects_mismatched_inputs(self):
        project, cache, receipt, spec, device = self.seed_inputs()
        for field in (*pub.RUNTIME, "resourceDigest", "assetDigest", "dlls"):
            with self.subTest(field=field), self.assertRaisesRegex(ValueError, "provenance"):
                pub.install_seed(project, cache, receipt, {**spec, field: None}, device)
        with self.assertRaisesRegex(ValueError, "Device"):
            pub.install_seed(project, cache, receipt, spec, dict(device, driver_version=4))
        with self.assertRaisesRegex(ValueError, "profile"):
            pub.install_seed(project, cache, dict(receipt, profile=5), spec, device)
        cache.write_bytes(cache.read_bytes() + b"corrupt")
        with self.assertRaisesRegex(ValueError, "changed"):
            pub.install_seed(project, cache, receipt, spec, device)
        self.assertFalse((project / ".azure").exists())

    def test_inventory_and_unlisted_asset(self):
        assets = self.base / "assets"
        assets.mkdir()
        file = assets / "a"
        file.write_text("first")
        items = {"assets/a": pub.sha(file)}
        pub.verify_tree(self.base, items)
        (assets / "extra").touch()
        with self.assertRaisesRegex(ValueError, "inventory"):
            pub.verify_tree(self.base, items)
        with self.assertRaises(ValueError):
            pub.exact(self.base, "../outside")

    def test_real_foreground_required(self):
        folder = self.base / "cold"
        folder.mkdir()
        (self.base / "room").mkdir()
        project = self.base / "room/project.azureproject"
        project.touch()
        pub.write(folder / "native.json", {"protected": True, "cache": {}})
        pub.write(folder / "result.json", dict(playerSHA256="0" * 64, projectSHA256=pub.sha(project),
                  argv=["exe", "--project", str(project), "", "", "", str(folder / "profile")],
                  sampling=[1280, 720], pacing=dict(focused=False, maximumRate=24)))
        with self.assertRaisesRegex(ValueError, "Foreground"):
            pub.startup(self.base, {"playerSHA256": "0" * 64}, "cold")

    def test_media_requires_review_and_preserves_entry(self):
        review = self.base / "review"
        review.mkdir()
        (review / "report.md").write_text("facts")
        (review / "review.mp4").write_bytes(b"validated separately")
        (self.base / "Launch Room.cmd").touch()
        spec = {k: "0" * 64 for k in pub.RUNTIME}
        pub.write(self.base / "combo.json", spec)
        pub.write(self.base / "entry-verified.json",
                  dict(active=self.old, approved=spec["projectLockSHA256"], command=["verified"]))
        for name, item in pub.STILLS.items():
            (self.live / name).write_bytes(b"original still")
            (review / item).write_bytes(b"reviewed still")
        current = pub.hashes(self.live, (*pub.FILES, *pub.STILLS))
        pub.write(review / "capture.json", dict(spec, sourceSHA256="1" * 64))
        pub.write(review / "receipt.json", dict(spec, sourceSHA256="1" * 64,
                                                outputSHA256=pub.sha(review / "review.mp4")))
        draft = self.base / "approval"
        approval = dict(approved=True, mediaOnly=True, current=current,
                        stills={name: pub.sha(review / item) for name, item in pub.STILLS.items()},
                        comboSHA256=pub.sha(self.base / "combo.json"),
                        captureSHA256=pub.sha(review / "capture.json"), reportSHA256=pub.sha(review / "report.md"),
                        reviewSHA256=pub.sha(review / "receipt.json"), movieSHA256=pub.sha(review / "review.mp4"),
                        launcherSHA256=pub.sha(self.base / "Launch Room.cmd"))
        pub.write(draft, dict(approval, approved=False))
        backup = self.base / "movie-backup"
        args = self.base, self.base, self.live, backup, review, draft
        with patch.object(pub, "validate", return_value=(spec, {}, {})), \
             patch.object(pub, "launch_command", return_value=["verified"]):
            with self.assertRaisesRegex(ValueError, "sign-off"):
                pub.publish(*args, media_only=True)
            self.assertFalse(backup.exists())
            self.assertEqual(pub.hashes(self.live), self.old)
            draft.unlink()
            pub.write(draft, approval)
            pub.publish(*args, media_only=True)
        self.assertEqual(pub.hashes(self.live)[pub.LINK], self.old[pub.LINK])
        self.assertEqual(pub.hashes(self.live)[pub.MOVIE], approval["movieSHA256"])
        self.assertEqual(pub.hashes(self.live, pub.STILLS), approval["stills"])
        pub.exchange(self.live, backup, True)
        self.assertEqual(pub.hashes(self.live, current), current)

    @unittest.skipUnless(os.name == "nt", "Windows shortcut")
    def test_shortcut_round_trip(self):
        (self.base / "Launch Room.cmd").touch()
        dest = self.base / "draft.lnk"
        pub.shortcut(self.base, {"playerSHA256": "a" * 64, "projectLockSHA256": "b" * 64}, dest)
        self.assertGreater(dest.stat().st_size, 0)


if __name__ == "__main__":
    unittest.main()
