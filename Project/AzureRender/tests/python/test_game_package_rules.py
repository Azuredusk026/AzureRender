"""Check package transactions, portable mounts, provenance and immutable hashes."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import json
import os
import pathlib
import subprocess
import sys
import tempfile
import unittest
import zipfile
from unittest.mock import patch
import build_game
from game_package_fixture import record_publication, require_publication, reuse_fixture_id


class GamePackageRules(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="azure_pack_rules_")
        self.root = pathlib.Path(self.temp.name)
        self.project = self.root / "source/project.azureproject"
        self.project.parent.mkdir()
        (self.project.parent / "content").mkdir()
        self.project.write_text(json.dumps({"schemaVersion": 1, "id": "game", "name": "Game",
            "mounts": [{"name": "assets", "path": "content"}], "startupScene": "assets:/start.azurelevel"}))
        (self.project.parent / "content/start.azurelevel").write_text('{"schemaVersion":1}')
        self.install = self.root / "engine"
        share = self.install / "share/AzureRender"
        (self.install / "bin").mkdir(parents=True)
        for name in ["AzureGameLauncher.exe", "AzurePlayer.exe", "AzureRender.exe", "AzureMetaGen.exe", "rmlui.dll"]:
            (self.install / "bin" / name).write_bytes(b"MZ fixture")
        for name in ["shaders/game-ui.vert.spv", "shaders/game-ui.frag.spv", "assets_public/fonts/LatoLatin-Regular.ttf"]:
            path = share / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"fixture")
        (share / "runtime-build.json").write_text(json.dumps({"configuration": "Release", "architecture": "x64", "engineVersion": "0.1"}))
        (share / "licenses").mkdir()
        for name in build_game.REQUIRED_LICENSES:
            (share / "licenses" / name).write_text("Upstream license fixture")
        self.output = self.root / "published"

    def tearDown(self):
        self.temp.cleanup()

    def validate(self, player, project):
        config = json.loads(project.read_text(encoding='utf-8'))
        root = project.parent / config["mounts"][0]["path"]
        if not (root / "start.azurelevel").is_file():
            raise ValueError("Startup missing")

    def build(self, **kwargs):
        return build_game.build_game(self.project, self.install, self.output, validator=self.validate, **kwargs)

    def test_local_mount_is_packaged_as_an_independent_tree(self):
        config = json.loads(self.project.read_bytes())
        config["mounts"][0]["localPath"] = ".azure/local/assets"
        self.project.write_text(json.dumps(config))
        assets = self.project.parent / ".azure/local/assets"
        assets.mkdir(parents=True)
        (assets.parent / "notes.txt").write_text("private")
        (assets / "start.azurelevel").write_text("local level")
        (assets / "skin.glb").write_bytes(b"local skin")
        (self.project.parent / "content/fallback.glb").write_bytes(b"fixture only")
        self.build()
        game = self.output / "game"
        self.assertEqual((game / "assets/start.azurelevel").read_text(), "local level")
        self.assertEqual((game / "assets/skin.glb").read_bytes(), b"local skin")
        self.assertFalse((game / "assets/fallback.glb").exists())
        self.assertFalse(list(game.rglob("notes.txt")))
        self.assertEqual(json.loads((game / "project.azureproject").read_bytes())["mounts"],
                         [{"name": "assets", "path": "assets"}])
        self.assertEqual(json.loads(self.project.read_bytes()), config)
        build_game.verify_package(self.output)

    def test_optional_content_root_matches_project_load(self):
        directory = self.project.parent
        mount = {"path": "content", "localPath": ".azure/local/assets"}
        self.assertEqual(build_game.project_content_root(directory, mount), directory / "content")
        (directory / "file").touch()
        (directory / "assets_private").mkdir()
        for invalid in ("", ".", "../other", "file", "assets_private"):
            with self.subTest(localPath=invalid), self.assertRaises(ValueError):
                build_game.project_content_root(directory, {**mount, "localPath": invalid})

    def test_native_executable_entry(self):
        manifest=self.build()
        self.assertEqual(manifest['entry'], 'Game.exe')
        self.assertTrue((self.output/'Game.exe').is_file())
        self.assertEqual(json.loads((self.output/'game-launch.json').read_text())['project'], 'game/project.azureproject')

    def test_command_entry_shares_native_launcher_and_unicode_project_descriptor(self):
        config = json.loads(self.project.read_text())
        config['name'] = '本地媒体工作间'
        self.project.write_text(json.dumps(config), encoding='utf-8')
        manifest = self.build()
        self.assertEqual(manifest['launcher'], 'AzureGameLauncher.exe')
        self.assertEqual((self.output / manifest['entry']).read_bytes(),
                         (self.output / manifest['launcher']).read_bytes())
        command = (self.output / 'start-game.cmd').read_bytes().decode('ascii')
        self.assertIn('"AzureGameLauncher.exe" %*', command)
        self.assertNotIn('AzurePlayer.exe', command)
        manifest['files'] = [entry for entry in manifest['files'] if entry['path'] != manifest['launcher']]
        (self.output / 'game_manifest.json').write_text(json.dumps(manifest), encoding='utf-8')
        with self.assertRaisesRegex(ValueError, 'missing AzureGameLauncher.exe'):
            build_game.verify_package(self.output)

    def test_project_title_can_match_the_launcher_alias(self):
        config = json.loads(self.project.read_text())
        config['name'] = 'azuregamelauncher'
        self.project.write_text(json.dumps(config), encoding='utf-8')
        manifest = self.build()
        build_game.verify_package(self.output)
        names = [entry['path'].casefold() for entry in manifest['files']]
        self.assertEqual(names.count('azuregamelauncher.exe'), 1)

    def test_missing_native_launcher_fails_before_project_validation(self):
        (self.install / "bin/AzureGameLauncher.exe").unlink()
        with patch.object(build_game, "validate_project") as validate:
            with self.assertRaisesRegex(ValueError, "native game launcher"):
                build_game.build_game(self.project, self.install, self.output)
        validate.assert_not_called()
        self.assertFalse(self.output.exists())

    @unittest.skipUnless(os.name == "nt", "Windows directory enumeration sharing")
    def test_publish_retries_after_a_directory_scan_releases_its_handle(self):
        rename = pathlib.Path.rename
        blocked = []

        def rename_with_scan(source, destination):
            if destination != self.output or blocked:
                return rename(source, destination)
            with os.scandir(source / "game") as entries:
                next(entries)
                try:
                    return rename(source, destination)
                except PermissionError as error:
                    blocked.append(error.winerror)
                    raise

        with patch.object(pathlib.Path, "rename", rename_with_scan):
            self.build()

        self.assertEqual(len(blocked), 1)
        self.assertIn(blocked[0], (5, 32, 33))
        build_game.verify_package(self.output)
        self.assertFalse(list(self.root.glob(".published-candidate-*")))

    def test_project_settings_survive_portable_packaging(self):
        settings = self.project.parent / "config/engine-settings.json"
        settings.parent.mkdir()
        settings.write_text(json.dumps({"schemaVersion": 1, "values": {"render.exposure": 1.25}}), encoding="utf-8")
        self.build()
        self.assertEqual((self.output / "game/config/engine-settings.json").read_bytes(), settings.read_bytes())
        build_game.verify_package(self.output)

    def test_reference_views_and_profile_survive_portable_packaging(self):
        config = self.project.parent / "config"
        config.mkdir()
        views = config / "reference-views.json"
        views.write_text(json.dumps({"schemaVersion": 1, "views": {"objects": {}},
            "objectVisibilityArithmetic": "profile-v1"}), encoding="utf-8")
        profile = config / "object-visibility-profile-v1.bin"
        profile.write_bytes(b"\x55" * 2097152)
        (config / "editor-only.json").write_text("{}")
        manifest = self.build()
        installed = self.output / "game/config"
        self.assertEqual((installed / views.name).read_bytes(), views.read_bytes())
        self.assertEqual(build_game.digest(installed / profile.name), build_game.digest(profile))
        self.assertFalse((installed / "editor-only.json").exists())
        entries = {entry["path"]: entry for entry in manifest["files"]}
        self.assertEqual(entries["game/config/" + profile.name]["sha256"], build_game.digest(profile))
        build_game.verify_package(self.output)
        (installed / profile.name).unlink()
        with self.assertRaises(ValueError):
            build_game.verify_package(self.output)
        previous = (self.output / "game_manifest.json").read_bytes()
        profile.unlink()
        with self.assertRaisesRegex(ValueError, "profile"):
            self.build(replace=True)
        self.assertEqual((self.output / "game_manifest.json").read_bytes(), previous)

    def test_portable_tree_and_hashes(self):
        cache = self.project.parent / "content/.azure"
        cache.mkdir()
        (cache / "private-machine-cache").write_text("cache")
        self.build()
        build_game.verify_package(self.output)
        self.assertEqual(json.loads((self.output / "game/project.azureproject").read_text())["mounts"][0]["path"], "assets")
        self.assertFalse((self.output / "bin/AzureRender.exe").exists())
        self.assertFalse((self.output / "bin/AzureMetaGen.exe").exists())
        self.assertFalse((self.output / "game/assets/.azure").exists())

        (self.output / "game/assets/start.azurelevel").write_text("tamper")
        with self.assertRaises(ValueError):
            build_game.verify_package(self.output)

    def test_package_includes_only_metadata_with_a_source_asset(self):
        content = self.project.parent / "content"
        live = content / "start.azurelevel.azmeta"
        orphan = content / "capture-room.azurelevel.azmeta"
        transient = content / "generated.tmp.azmeta"
        (content / "generated.tmp").write_bytes(b"cache")
        live.write_text('{"id":"startup"}', encoding="utf-8")
        orphan.write_text('{"id":"old-capture"}', encoding="utf-8")
        transient.write_text('{"id":"generated"}', encoding="utf-8")

        manifest = self.build()

        paths = {entry["path"] for entry in manifest["files"]}
        self.assertIn("game/assets/start.azurelevel.azmeta", paths)
        self.assertNotIn("game/assets/capture-room.azurelevel.azmeta", paths)
        self.assertNotIn("game/assets/generated.tmp.azmeta", paths)
        self.assertEqual((self.output / "game/assets" / live.name).read_bytes(), live.read_bytes())
        self.assertTrue(orphan.is_file())
        build_game.verify_package(self.output)

    def test_failure_retains_existing_package(self):
        self.build()
        original = (self.output / "game_manifest.json").read_bytes()
        def fail(player, project):
            if player != self.install / 'bin/AzurePlayer.exe':
                raise ValueError("Candidate validation failed")
        with self.assertRaises(ValueError):
            build_game.build_game(self.project, self.install, self.output, replace=True, validator=fail)
        self.assertEqual((self.output / "game_manifest.json").read_bytes(), original)
        build_game.verify_package(self.output)
        self.assertFalse(list(self.root.glob(".published-candidate-*")))

    def test_successful_replace_and_conflict(self):
        self.build()
        with self.assertRaises(ValueError):
            self.build()
        (self.project.parent / "content/extra.txt").write_text("extra")
        self.build(replace=True)
        self.assertTrue((self.output / "game/assets/extra.txt").is_file())
        build_game.verify_package(self.output)

    def test_release_fonts_and_private_boundary(self):
        metadata = self.install / "share/AzureRender/runtime-build.json"
        metadata.write_text('{"configuration":"Debug","architecture":"x64"}')
        with self.assertRaises(ValueError):
            self.build()
        metadata.write_text('{"configuration":"Release","architecture":"x64"}')
        secret = self.project.parent / "content/assets_private"
        secret.mkdir()
        (secret / "secret.gltf").write_text("secret")
        with self.assertRaises(ValueError):
            self.build()
        secret.rename(secret.with_name("ordinary"))
        (self.install / "share/AzureRender/assets_public/fonts/LatoLatin-Regular.ttf").unlink()
        with self.assertRaises(ValueError):
            self.build()

    def test_vector_and_chinese_licenses_are_required(self):
        self.assertIn("NanoSVG-LICENSE.txt", build_game.REQUIRED_LICENSES)
        self.assertIn("NotoSansCJK-LICENSE.txt", build_game.REQUIRED_LICENSES)

    def declare_notices(self, notices):
        path = self.install / "share/AzureRender/runtime-build.json"
        metadata = json.loads(path.read_bytes())
        metadata["noticeDigests"] = notices
        path.write_text(json.dumps(metadata), encoding="utf-8")

    def test_notices_follow_the_release_build(self):
        name = "FSR1-LICENSE.txt"
        notice = self.install / "share/AzureRender/licenses" / name
        notice.write_bytes(b"Original notice")
        self.declare_notices({name: build_game.digest(notice)})
        notice.unlink()
        with self.assertRaisesRegex(ValueError, name):
            self.build()
        self.assertFalse(self.output.exists())
        notice.write_bytes(b"Changed notice")
        with self.assertRaisesRegex(ValueError, name):
            self.build()
        notice.write_bytes(b"Original notice")
        self.build()
        build_game.verify_package(self.output)

    def test_reindexing_the_game_cannot_hide_a_changed_notice(self):
        name = "vulkan-memory-allocator-LICENSE.txt"
        relative = "share/AzureRender/licenses/" + name
        original = self.install / relative
        original.write_bytes(b"Original notice")
        self.declare_notices({name: build_game.digest(original)})
        self.build()
        replacement = self.output / relative
        replacement.write_bytes(b"Changed notice")
        index = self.output / "game_manifest.json"
        manifest = json.loads(index.read_bytes())
        entry = next(row for row in manifest["files"] if row["path"] == relative)
        entry.update(size=replacement.stat().st_size, sha256=build_game.digest(replacement))
        index.write_text(json.dumps(manifest), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, name):
            build_game.verify_package(self.output)

    def test_notice_inventory_rejects_ambiguous_and_nonlocal_names(self):
        digest = "0" * 64
        for notices in (None, [], {}, {"../source.txt": digest}, {"a\\b.txt": digest},
                        {"a.txt": digest, "A.txt": digest}, {"a.txt": "invalid"}):
            with self.subTest(notices=notices):
                self.declare_notices(notices)
                with self.assertRaisesRegex(ValueError, "notice inventory"):
                    self.build()
                self.assertFalse(self.output.exists())

    def test_output_cannot_overlap_inputs(self):
        with self.assertRaises(ValueError):
            build_game.build_game(self.project, self.install, self.project.parent / "out", validator=self.validate)
        self.output.mkdir()
        (self.output / "user-file.txt").write_text("preserve")
        with self.assertRaises(ValueError):
            self.build(replace=True)
        self.assertEqual((self.output / "user-file.txt").read_text(), "preserve")

    def test_private_mount_name_is_rejected(self):
        config = json.loads(self.project.read_text())
        config["mounts"][0]["name"] = "assets_private"
        self.project.write_text(json.dumps(config))
        with self.assertRaises(ValueError):
            self.build()

    def test_delivery_documents_are_immutable(self):
        (self.project.parent / "GAME-GUIDE.md").write_text("Controls and quest")
        (self.project.parent / "QUALITY.json").write_text('{"width":1920,"height":1080}')
        self.build()
        self.assertEqual((self.output / "GAME-GUIDE.md").read_text(), "Controls and quest")
        self.assertEqual(json.loads((self.output / "QUALITY.json").read_text())["width"], 1920)
        launch = json.loads((self.output / 'game-launch.json').read_text())
        self.assertEqual((launch['width'], launch['height']), (1920, 1080))
        (self.output / "GAME-GUIDE.md").write_text("tamper")
        with self.assertRaises(ValueError):
            build_game.verify_package(self.output)

    def test_delivery_document_directory_is_rejected(self):
        (self.project.parent / "GAME-GUIDE.md").mkdir()
        with self.assertRaises(ValueError):
            self.build()

    def test_delivery_resolution_rejects_command_text(self):
        (self.project.parent / "QUALITY.json").write_text('{"width":"1920 & echo injected","height":1080}')
        with self.assertRaises(ValueError):
            self.build()

    def test_delivery_quality_requires_an_object(self):
        (self.project.parent / "QUALITY.json").write_text('[]')
        with self.assertRaises(ValueError):
            self.build()

    def test_project_validation_default_budget(self):
        with patch.object(build_game.subprocess,'run',return_value=subprocess.CompletedProcess([],0,'','')) as launch:
            build_game.validate_project(self.install/'bin/AzurePlayer.exe',self.project)
        self.assertEqual(launch.call_args.kwargs['timeout'],1800)

    def test_explicit_budget_reaches_both_player_checks(self):
        with patch.object(build_game.subprocess,'run',return_value=subprocess.CompletedProcess([],0,'','')) as launch:
            build_game.build_game(self.project,self.install,self.output,validation_timeout=61.25)
        self.assertEqual(launch.call_count,2)
        self.assertEqual([call.kwargs['timeout'] for call in launch.call_args_list],[61.25,61.25])
        first, second = [call.args[0] for call in launch.call_args_list]
        self.assertEqual(first[0], str(self.install / "bin/AzurePlayer.exe"))
        self.assertNotEqual(first[2], str(self.project))
        self.assertEqual(first[1:], ["--project", second[2], "--check-project"])
        self.assertEqual(second[-1], "--check-project")
        self.assertEqual(pathlib.Path(second[0]), pathlib.Path(second[2]).parents[1] / "bin/AzurePlayer.exe")
        build_game.verify_package(self.output)

    def test_direct_validation_budget(self):
        for budget in [.25,3600]:
            with patch.object(build_game.subprocess,'run',return_value=subprocess.CompletedProcess([],0,'','')) as launch:
                build_game.validate_project(self.install/'bin/AzurePlayer.exe',self.project,timeout=budget)
            self.assertEqual(launch.call_args.kwargs['timeout'],budget)

    def test_invalid_validation_budgets_reject_before_launch(self):
        for budget in [0,-1,True,'60',float('nan'),float('inf'),3600.01,10**1000]:
            with self.subTest(budget=budget),patch.object(build_game.subprocess,'run') as launch:
                with self.assertRaises(ValueError):
                    build_game.build_game(self.project,self.install,self.output,validation_timeout=budget)
                launch.assert_not_called()
                self.assertFalse(self.output.exists())
                with self.assertRaises(ValueError):
                    build_game.validate_project(self.install/'bin/AzurePlayer.exe',self.project,timeout=budget)
                launch.assert_not_called()

    def test_validation_timeout_retains_existing_package(self):
        self.build();original=(self.output/'game_manifest.json').read_bytes()
        def validate(player,project,timeout):
            if player != self.install / "bin/AzurePlayer.exe":raise subprocess.TimeoutExpired([str(player)],timeout)
        with patch.object(build_game,'validate_project',side_effect=validate):
            with self.assertRaises(subprocess.TimeoutExpired):
                build_game.build_game(self.project,self.install,self.output,replace=True,validation_timeout=.01)
        self.assertEqual((self.output/'game_manifest.json').read_bytes(),original)
        build_game.verify_package(self.output)
        self.assertFalse(list(self.root.glob('.published-candidate-*')))

    def test_validation_writes_only_the_isolated_snapshot(self):
        original = self.project.read_bytes()
        source = self.project.parent / "content"
        seen = []

        def validator(player, project):
            self.assertNotEqual(project, self.project)
            self.assertEqual(project.parent.name, "game")
            cache = project.parent / ".azure"
            self.assertFalse(cache.exists())
            cache.mkdir()
            (cache / "machine.cache").write_bytes(b"scratch")
            (project.parent / "assets/start.azurelevel.azmeta").write_bytes(b"sidecar")
            seen.append((player, project))

        build_game.build_game(self.project, self.install, self.output, validator=validator)
        self.assertEqual(len(seen), 2)
        self.assertEqual(seen[0][0], self.install / "bin/AzurePlayer.exe")
        self.assertEqual(seen[1][0], seen[0][1].parents[1] / "bin/AzurePlayer.exe")
        self.assertEqual(seen[0][1], seen[1][1])
        self.assertEqual(self.project.read_bytes(), original)
        self.assertFalse((source / "start.azurelevel.azmeta").exists())
        self.assertFalse((self.project.parent / ".azure").exists())
        self.assertFalse((self.output / "game/.azure").exists())
        self.assertEqual((self.output / "game/assets/start.azurelevel.azmeta").read_bytes(), b"sidecar")

    def test_portable_archive_inventory_and_receipt(self):
        self.output = self.root / "独立 发行包.v1"
        stages = []
        manifest = self.build(archive=True, progress=build_game.Progress(stages.append))
        self.assertEqual(stages, ["preflight", "project", "validate-project", "runtime",
                                 "validate-package", "index", "verify", "archive", "verify-archive", "commit"])
        bundle = self.root / "独立 发行包.v1.zip"
        with zipfile.ZipFile(bundle) as zipped:
            self.assertEqual(len(zipped.infolist()), len(manifest["files"]) + 1)
            for item in manifest["files"]:
                self.assertEqual(zipped.read(self.output.name + "/" + item["path"]),
                                 (self.output / item["path"]).read_bytes())
        receipt = build_game.build_receipt(self.output, manifest, True)
        self.assertEqual(receipt["archive"]["sha256"], build_game.digest(bundle))
        self.assertEqual(receipt["archive"]["bytes"], bundle.stat().st_size)
        self.assertEqual(receipt["bytes"], sum(x["size"] for x in manifest["files"]))
        self.assertEqual(receipt["manifestSha256"], build_game.digest(self.output / "game_manifest.json"))
        self.assertEqual(build_game.verify_package(self.output, archive=True), manifest)
        # An unrelated file cannot enter a ZIP by being dropped beside a previous build.
        with zipfile.ZipFile(bundle, "a") as zipped:
            zipped.writestr("extra.txt", "foreign")
        with self.assertRaisesRegex(ValueError, "Archive file count"):
            build_game.verify_package(self.output, archive=True)
        old = build_game.digest(bundle)
        with self.assertRaises(ValueError):
            self.build(archive=True, replace=True)
        self.assertEqual(build_game.digest(bundle), old)

    def test_release_archive_uses_the_verified_file_content(self):
        manifest = self.build(archive=True)
        path = build_game.archive_path(self.output)
        with zipfile.ZipFile(path) as original:
            data = [(item.filename, original.read(item)) for item in original.infolist()]
        with zipfile.ZipFile(path, "w") as different:
            for name, value in data:
                if name.endswith("/Game.exe"):
                    value = bytes(len(value))
                different.writestr(name, value)
        with self.assertRaisesRegex(ValueError, "Archive hash mismatch"):
            build_game.verify_package(self.output, archive=True)
        self.assertEqual(build_game.verify_package(self.output), manifest)

    def test_resource_copy_and_independent_readback_detect_same_size_changes(self):
        shaders = pathlib.Path("share/AzureRender/shaders")
        for i in range(71):
            (self.install / shaders / f"variant-{i}.spv").write_bytes(bytes([i]) * (i + 1))

        def change_runtime(player, project):
            if player.parent.parent != self.install:
                (player.parent.parent / shaders / "variant-63.spv").write_bytes(b"x" * 64)

        with self.assertRaisesRegex(ValueError, "hash mismatch: .*variant-63.spv"):
            build_game.build_game(self.project, self.install, self.output, validator=change_runtime, archive=True)
        self.assertFalse(self.output.exists())
        self.assertFalse(build_game.archive_path(self.output).exists())
        self.assertFalse(list(self.root.glob(".published*")))

        manifest = self.build(archive=True)
        self.assertEqual(build_game.verify_package(self.output, archive=True), manifest)
        paths = [pathlib.Path(row["path"]) for row in manifest["files"]]
        self.assertEqual(paths, sorted(paths))
        self.assertEqual(sum(p.name.startswith("variant-") for p in paths), 71)

    def test_unlisted_files_cannot_enter_the_verified_directory(self):
        self.build()
        (self.output / "bin/foreign.dll").write_bytes(b"foreign")
        with self.assertRaisesRegex(ValueError, "Unlisted game package file"):
            build_game.verify_package(self.output)
        (self.output / "bin/foreign.dll").unlink()
        (self.output / "bin/AzurePlayer.exe").unlink()
        with self.assertRaisesRegex(ValueError, "hash mismatch: bin/AzurePlayer.exe"):
            build_game.verify_package(self.output)

    def test_preflight_preserves_unrelated_output_and_archive(self):
        bundle = build_game.archive_path(self.output)
        bundle.write_bytes(b"user data")
        with self.assertRaisesRegex(ValueError, "no matching package"):
            self.build(archive=True, replace=True)
        self.assertEqual(bundle.read_bytes(), b"user data")
        self.assertFalse(self.output.exists())
        bundle.unlink()
        self.build(archive=True)
        before = build_game.digest(bundle)
        with self.assertRaisesRegex(ValueError, "sibling ZIP"):
            self.build(replace=True)
        config = json.loads(self.project.read_bytes())
        config["id"] = "independent-project"
        self.project.write_text(json.dumps(config))
        with self.assertRaisesRegex(ValueError, "another project"):
            self.build(archive=True, replace=True)
        self.assertEqual(build_game.digest(bundle), before)
        build_game.verify_package(self.output, archive=True)

    def test_publication_checkpoint_binds_game_editor_and_rollback(self):
        self.build()
        binaries = self.install / "bin"
        editor = binaries / "AzureRender.exe"
        evidence = self.root / "evidence"
        evidence.mkdir()
        for name in ("editor-report.json", "editor.log", "failure-rollback.log"):
            (evidence / name).write_bytes(b"fixture")
        inputs = (binaries, editor, self.output, evidence)
        digest = record_publication(*inputs)
        require_publication(*inputs, digest)
        with self.assertRaisesRegex(ValueError, "Unexpected game publication"):
            require_publication(*inputs, "0" * 64)
        for path in (editor, binaries / "AzurePlayer.exe", self.output / "game_manifest.json",
                     evidence / "editor-report.json", evidence / "editor.log", evidence / "failure-rollback.log"):
            with self.subTest(path=path.name):
                before = path.read_bytes()
                path.write_bytes(before + b"changed")
                with self.assertRaisesRegex(ValueError, "inputs or evidence"):
                    require_publication(*inputs, digest)
                path.write_bytes(before)
        replica = self.root / "replica"
        replica.mkdir()
        (replica / "game_manifest.json").write_bytes((self.output / "game_manifest.json").read_bytes())
        with self.assertRaisesRegex(ValueError, "inputs or evidence"):
            require_publication(binaries, editor, replica, evidence, digest)
        (self.output / "bin/AzurePlayer.exe").write_bytes(b"replaced")
        with self.assertRaisesRegex(ValueError, "Published Player"):
            record_publication(*inputs)
        with self.assertRaises(ValueError):
            build_game.verify_package(self.output)

    def test_fixture_reuse_requires_a_matching_project_and_replay(self):
        manifest = self.build()
        config = json.loads(self.project.read_bytes())
        config["id"] = "new"
        log = self.root / "player.log"
        for name, identifier in (("Another", "game"), ("Game", "other"), ("Game", "game")):
            self.project.write_text(json.dumps(config))
            log.write_text(f"Project loaded: {name} ({identifier})\n", encoding="utf-8")
            reuse_fixture_id(self.project, self.output, log)
            matching = name == manifest["name"] and identifier == manifest["projectId"]
            self.assertEqual(json.loads(self.project.read_bytes())["id"], "game" if matching else "new")
        self.build(replace=True)

    def test_cancel_and_failed_second_rename_preserve_pair(self):
        self.build(archive=True)
        archive = build_game.archive_path(self.output)
        previous = (build_game.digest(archive), build_game.digest(self.output / "game_manifest.json"))
        (self.project.parent / "content/another.txt").write_text("new asset")

        def unchanged():
            self.assertEqual((build_game.digest(archive), build_game.digest(self.output / "game_manifest.json")), previous)
            self.assertFalse(list(self.root.glob(".published*")))
            self.assertFalse((self.output / "game/assets/another.txt").exists())
            build_game.verify_package(self.output, archive=True)

        marker = self.root / "cancel"
        for stop in ("preflight", "validate-package", "verify-archive", "commit"):
            def stop_here(stage):
                if stage == stop:
                    marker.touch()
            with self.assertRaises(build_game.BuildCancelled):
                self.build(archive=True, replace=True, progress=build_game.Progress(stop_here, marker))
            marker.unlink()
            unchanged()

        rename = pathlib.Path.rename

        def fail_install(path, dest):
            if dest == archive and "-candidate-" in path.name:
                raise OSError("ZIP destination is busy")
            return rename(path, dest)

        with patch.object(pathlib.Path, "rename", fail_install):
            with self.assertRaisesRegex(OSError, "destination is busy"):
                self.build(archive=True, replace=True)
        unchanged()
        self.build(archive=True, replace=True)
        self.assertNotEqual(build_game.digest(archive), previous[0])
        build_game.verify_package(self.output, archive=True)

    def test_destination_appearing_during_copy_is_untouched(self):
        def race(stage):
            if stage == "runtime":
                self.output.mkdir()
                (self.output / "user.txt").write_text("must survive")
        with self.assertRaisesRegex(ValueError, "destination changed"):
            self.build(progress=build_game.Progress(race))
        self.assertEqual((self.output / "user.txt").read_text(), "must survive")
        self.assertFalse(list(self.root.glob(".published*")))

    def test_choose_empty_folder_and_detect_external_edits_in_existing_tree(self):
        self.output.mkdir()
        self.build(archive=True)
        note = self.output / "game/assets/artist-notes.txt"
        archive = build_game.archive_path(self.output)
        before = build_game.digest(archive)

        def save_note(stage):
            if stage == "verify":
                note.write_bytes(b"work in progress")

        with self.assertRaisesRegex(ValueError, "destination changed"):
            self.build(archive=True, replace=True, progress=build_game.Progress(save_note))
        self.assertEqual(note.read_bytes(), b"work in progress")
        self.assertEqual(build_game.digest(archive), before)
        self.assertFalse(list(self.root.glob(".published*")))

    def test_failed_startup_preserves_previous_package(self):
        self.build(archive=True)
        bundle = build_game.archive_path(self.output)
        before = build_game.digest(bundle)
        with patch.object(build_game, "test_start", side_effect=ValueError("startup failed")):
            with self.assertRaisesRegex(ValueError, "startup failed"):
                self.build(archive=True, replace=True, test_launch=True)
        self.assertEqual(before, build_game.digest(bundle))
        build_game.verify_package(self.output, archive=True)

    def test_archive_rejects_aliases_and_generated_content(self):
        package = self.build()
        first = package["files"][0]
        for name in ("../outside", "D:/tmp", "/a", "a//b", "a/b.", "a\\b", "a/./b",
                     "captures/a", "game/.azure/cache", "GAME_MANIFEST.JSON", first["path"].swapcase()):
            alias = dict(first, path=name)
            changed = dict(package, files=package["files"] + [alias])
            with self.subTest(path=name), self.assertRaises(ValueError):
                list(build_game.inventory(changed))

    def example(self, name, data=b"{}"):
        root = self.install / "share/AzureRender/assets_public" / name
        root.mkdir(parents=True, exist_ok=True)
        (root / "project.azureproject").write_bytes(data)
        return root

    def studio_library(self):
        root = self.install / "share/AzureRender/assets_public/studiolights/world"
        (root / "previews").mkdir(parents=True)
        rows = []
        for name in ["loft", "sky", "forest", "hall"]:
            rows.append(dict(id=name, image=name + ".exr", bytes=3, sphereSha256="a"*64))
            (root / "previews" / (name + ".png")).write_bytes(b"icon")
            (root / (name + ".exr")).write_bytes(b"rgb")
            (root / "previews" / (name + ".exr")).write_bytes(b"small")
        (root / "catalog.json").write_text(json.dumps(dict(schemaVersion=1, worlds=rows)))
        return root, self.output / root.relative_to(self.install)

    def test_studio_library_filters_levels_and_kept_examples(self):
        source, result = self.studio_library()
        game = self.project.parent / "content"
        (game / "start.azurelevel").write_text(
            r'{"renderSettings":{"worldEnvironment":{"studioLight":"l\u006fft"}}}')
        (game / "outside.azscene").write_text('worldEnvironment {"schemaVersion":1,"studioLight":"sky"}\n')
        for name in ("hall", "forest"):
            (self.example(name) / "day.azurelevel").write_text(
                json.dumps({"renderSettings": {"worldEnvironment": {"studioLight": name}}}))
        self.build(filter_examples=True, keep_examples=["hall"], archive=True)
        build_game.verify_package(self.output, archive=True)
        self.assertEqual([row["id"] for row in json.loads((result / "catalog.json").read_bytes())["worlds"]],
                         ["loft", "sky", "hall"])
        self.assertEqual(sorted(f.name for f in result.glob("*.exr")), ["hall.exr", "loft.exr", "sky.exr"])
        self.assertTrue((result / "previews/sky.exr").is_file())
        self.assertTrue((result / "previews/sky.png").is_file())
        self.assertFalse((result / "previews/forest.png").exists())
        self.assertFalse((result / "previews/forest.exr").exists())
        self.assertEqual(len(json.loads((source / "catalog.json").read_bytes())["worlds"]), 4)

    def test_studio_library_respects_full_export_and_script_paths(self):
        _, result = self.studio_library()
        self.build()
        self.assertEqual(len(list(result.glob("*.exr"))), 4)
        self.build(replace=True, filter_examples=True)
        self.assertFalse(result.exists())
        (self.project.parent / "content/sky.lua").write_text('local path="engine:/assets_public/studiolights/world/"')
        self.build(replace=True, filter_examples=True)
        self.assertEqual(len(list(result.glob("*.exr"))), 4)

    def test_studio_library_missing_references_stop_publication(self):
        source, _ = self.studio_library()
        (source / "loft.exr").write_bytes(b"x")
        for name, error in (("missing", "Unknown studio lights"), ("loft", "Incomplete studio light")):
            (self.project.parent / "content/start.azurelevel").write_text(
                json.dumps({"renderSettings": {"worldEnvironment": {"studioLight": name}}}))
            with self.assertRaisesRegex(ValueError, error):
                self.build(filter_examples=True)
            self.assertFalse(self.output.exists())

    def test_example_selection_is_opt_in_and_full_packages_stay_compatible(self):
        self.example("standalone")
        full = self.build()
        self.assertNotIn("publicExamples", full)
        self.assertNotIn("publicExamples", build_game.build_receipt(self.output, full))
        self.assertTrue((self.output / "share/AzureRender/assets_public/standalone/project.azureproject").is_file())
        selected = self.build(filter_examples=True, replace=True, archive=True)
        report = dict(schemaVersion=1, pinned=[], referenced=[], omitted=["standalone"], omittedFiles=1, omittedBytes=2)
        self.assertEqual(selected["publicExamples"], report)
        self.assertEqual(build_game.build_receipt(self.output, selected, archive=True)["publicExamples"], report)
        self.assertEqual(build_game.verify_package(self.output, archive=True), selected)
        self.assertFalse((self.output / "share/AzureRender/assets_public/standalone").exists())
        self.assertEqual([row for row in full["files"] if "/standalone/" not in row["path"]], selected["files"])

    def test_example_selection_follows_the_mounted_snapshot_shared_assets_and_transitive_cycles(self):
        self.example("north", b"assets_public/south/game/npc")
        self.example("south/game", b"engine:/assets_public/north/guide")
        self.example("south/game/nested")
        self.example("shared")
        self.example("other", b"assets_public/unseen/asset")
        self.example("unseen", b"assets_public/other/asset")
        self.example("north-west")
        (self.install / "share/AzureRender/assets_public/common.lua").write_bytes(b"ASSETS_PUBLIC//./shared/a")
        (self.project.parent / "content/story.lua").write_bytes(b"engine:/assets_public/north/actor")
        full = self.build()
        manifest = self.build(filter_examples=True, replace=True)
        report = manifest["publicExamples"]
        self.assertEqual(report["referenced"], ["north", "shared", "south/game"])
        self.assertEqual(report["omitted"], ["north-west", "other", "unseen"])
        self.assertTrue((self.output / "share/AzureRender/assets_public/south/game/nested/project.azureproject").is_file())
        self.assertEqual(report["omittedFiles"], len(full["files"]) - len(manifest["files"]))
        self.assertEqual(report["omittedBytes"], sum(r["size"] for r in full["files"]) -
                         sum(r["size"] for r in manifest["files"]))

    def test_example_selection_keeps_computed_paths_with_declared_dependencies(self):
        self.example("第 一站/game", b"engine:/assets_public/leaf/asset")
        self.example("leaf")
        self.example("idle")
        (self.project.parent / "content/script.lua").write_bytes(b'local path="engine:/assets_public/" .. id')
        report = self.build(filter_examples=True, keep_examples=["第 一站/game"])["publicExamples"]
        self.assertEqual(report["pinned"], ["第 一站/game"])
        self.assertEqual(report["referenced"], ["leaf"])
        self.assertEqual(report["omitted"], ["idle"])

    def test_example_selection_recognizes_json_escapes_case_and_block_boundaries(self):
        self.example("港口")
        self.example("rain")
        self.example("idle")
        data = json.dumps(["engine:/assets_public/港口/雨", r"ASSETS_PUBLIC\RAIN\Z"]).replace("/", "\\/")
        (self.project.parent / "content/story.json").write_bytes(b" " * (256 * 1024 - 19) + data.encode())
        report = self.build(filter_examples=True)["publicExamples"]
        self.assertEqual(report["referenced"], ["rain", "港口"])
        self.assertEqual(report["omitted"], ["idle"])

    def test_example_selection_rejects_bad_pins_and_preserves_the_last_delivery(self):
        self.example("good")
        previous = self.build(archive=True)
        for pins in (["unknown"], ["GOOD"], ["../good"], [""], ["good/."], ["/good"], ["a\\b"],
                     ["c:/good"], ["good", "good"], ["good", "GOOD"], [17], ["good\0"]):
            with self.subTest(pins=pins), self.assertRaises(ValueError):
                self.build(filter_examples=True, keep_examples=pins, replace=True, archive=True)
        with self.assertRaisesRegex(ValueError, "requires --filter-examples"):
            self.build(keep_examples=["good"], replace=True)
        self.assertEqual(build_game.verify_package(self.output, archive=True), previous)

    def test_example_selection_rechecks_the_manifest_and_the_files_in_isolation(self):
        self.example("skip")
        self.example("keep")
        package = self.build(filter_examples=True, keep_examples=["keep"])
        path = self.output / "game_manifest.json"
        for change in (dict(schemaVersion=2), dict(schemaVersion=True), dict(pinned=[]), dict(omittedFiles=-1),
                       dict(omitted=["keep"]), dict(omitted=["../skip"]), dict(omittedBytes=False),
                       dict(referenced=["skip"]), dict(pinned=[], referenced=["keep"]), dict(omitted=["keep/child"])):
            broken = dict(package, publicExamples=dict(package["publicExamples"], **change))
            path.write_text(json.dumps(broken))
            with self.subTest(change=change), self.assertRaises(ValueError):
                build_game.verify_package(self.output)
        leak = "share/AzureRender/assets_public/SKIP/leak.txt"
        (self.output / leak).parent.mkdir(parents=True)
        (self.output / leak).write_bytes(b"unexpected")
        package["files"].append(dict(path=leak, size=10, sha256=build_game.digest(self.output / leak)))
        path.write_text(json.dumps(package))
        with self.assertRaisesRegex(ValueError, "Omitted public example"):
            build_game.verify_package(self.output)

    def test_example_selection_rejects_a_late_reference_before_commit(self):
        self.example("skipped")

        def mutate(player, project):
            if player.parent.parent != self.install:
                (project.parent / "assets/late.lua").write_bytes(b"engine:/assets_public/skipped/a")

        with self.assertRaisesRegex(ValueError, "references differ"):
            build_game.build_game(self.project, self.install, self.output, validator=mutate, filter_examples=True)
        self.assertFalse(self.output.exists())

    def test_example_catalog_is_relative_and_lists_each_outer_project_once(self):
        from game_public_assets import write_catalog
        share = self.install / "share/AzureRender"
        (share / "tools").mkdir()
        self.example("二号站")
        self.example("first/game")
        self.example("first/game/inner")
        write_catalog(share)
        self.assertEqual(json.loads((share / "tools/public-examples.json").read_bytes()),
                         dict(schemaVersion=1, roots=["first/game", "二号站"]))

    def test_cli_rejects_nonfinite_validation_budget(self):
        result=subprocess.run([sys.executable,str(pathlib.Path(build_game.__file__)),'--project',str(self.project),
            '--install',str(self.install),'--output',str(self.output),'--validation-timeout','nan'],capture_output=True,text=True)
        self.assertEqual(result.returncode,1,result.stdout+result.stderr)
        self.assertIn('validation timeout',result.stderr.lower())
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
