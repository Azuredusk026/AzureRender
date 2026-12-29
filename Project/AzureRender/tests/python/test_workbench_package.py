"""Exercise the local workbench inventory and launch checks without private inputs or a GPU."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import json
from pathlib import Path
import runpy
import shutil
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import build_game
import package_render_workbench as package
import study_launcher


class StudyInputRules(unittest.TestCase):
    def test_presentation_keeps_the_timing_project_separate(self):
        preview = runpy.run_path(str(package.ROOT / "experiments/thesis/tools/npr_study/presentation_preview.py"))
        verify = runpy.run_path(str(package.STUDY / "verify.py"))["verify"]
        original = preview["source_identity"]()
        with tempfile.TemporaryDirectory() as temp:
            project = Path(temp) / "study"
            shutil.copytree(package.STUDY, project, ignore=shutil.ignore_patterns("local", ".azure"))
            verify(project)
            preview["configure_project"](project)
            verify(project, presentation=True)
            study = package.read_json(project / "npr-study.json")
            self.assertEqual([shot["label"] for shot in study["scenes"]], ["Portrait", "Detail", "Path Compare"])
            self.assertIs(study["posePreset"]["showToggle"], False)
            self.assertIs(study["preservePathAcrossScenes"], True)
            self.assertEqual(study["editorChrome"], "study")
            pose = package.read_json(project / "config/expression-PortraitBalance.json")
            with self.assertRaisesRegex(ValueError, "Animation contract"):
                verify(project)
            for level in (project / "assets").glob("*.azurelevel"):
                doc = package.read_json(level)
                hero = next(node for node in doc["nodes"] if node["id"] == "hero")
                animator = hero["components"]["azure.animator"]["data"]
                self.assertEqual(json.loads(animator["expression"]), pose)
                self.assertEqual(animator["expressionWeight"], 1.)
                settings = doc["renderSettings"]
                self.assertEqual(settings["outline"], .85)
                self.assertEqual(package.read_json(package.STUDY / "assets" / level.name)["renderSettings"]["outline"], .48)
                self.assertTrue(settings["background"])
                self.assertEqual(settings["skyMode"], 2)
                self.assertEqual(settings["vignetteStrength"], 0)
            animator["expressionWeight"] = 0.
            package.write_json(level, doc)
            with self.assertRaisesRegex(ValueError, "Embedded portrait pose"):
                verify(project, presentation=True)
            shader = preview["shader_variant"](preview["SHADER_SOURCE"].read_text(encoding="utf-8"))
            self.assertIn("min(diagonalA, diagonalB)", shader)
            self.assertIn("mix(color * tint", shader)
            self.assertIn("horizonMask", shader)
            self.assertNotIn("floorColor", shader)
        self.assertEqual(preview["source_identity"](), original)

    def test_launchers_use_the_startup_scene_without_scripted_document_switches(self):
        for launcher in (package.LAUNCHER, (package.STUDY / "OpenStudy.cmd").read_bytes()):
            self.assertNotIn(b"--editor-actions", launcher)
            self.assertNotIn(b"presentation.json", launcher)
            self.assertIn(b"--editor-project", launcher)
            self.assertIn(b"AZURE_STUDY_REPLAY", launcher)

    def test_presentation_refuses_a_shared_timing_level_before_any_write(self):
        preview = runpy.run_path(str(package.ROOT / "experiments/thesis/tools/npr_study/presentation_preview.py"))
        with tempfile.TemporaryDirectory() as temp:
            project = Path(temp) / "study"
            shutil.copytree(package.STUDY, project, ignore=shutil.ignore_patterns("local", ".azure"))
            level = project / "assets/03-paths.azurelevel"
            (project.parent / "alias").hardlink_to(level)
            before = {path: package.digest(path) for path in project.rglob("*") if path.is_file()}
            with self.assertRaisesRegex(ValueError, "private copies"):
                preview["configure_project"](project)
            self.assertEqual(before, {path: package.digest(path) for path in before})

    def test_verified_files_must_also_match_the_public_study_lock(self):
        inputs = package.read_json(package.STUDY / "inputs.json")["files"]
        verified = {Path("assets/local") / item["target"]: (item["bytes"], item["sha256"]) for item in inputs}
        self.assertTrue(verified.keys() <= set(package.project_files(package.STUDY, verified)))
        path = next(iter(verified))
        size, sha = verified[path]
        for invalid in ((size, sha[::-1]), (size + 1, sha), None):
            with self.subTest(entry=invalid), self.assertRaisesRegex(ValueError, "Local study input mismatch"):
                package.project_files(package.STUDY, {**verified, path: invalid})


class WorkbenchPackageRules(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="workbench-package-")
        self.addCleanup(temp.cleanup)
        parent = Path(temp.name).resolve()
        self.root = parent / "工作台 Moved"
        self.output = parent / "build/runs/example/evidence"
        self.output.mkdir(parents=True)
        self.enterContext(patch.object(package, "BUILD", parent / "build"))
        self.enterContext(patch.object(package, "project_files", return_value=[Path("project.azureproject")]))
        self.scene = "assets:/start.azurelevel"
        self.project = self.root / "project/project.azureproject"
        self.write("project/project.azureproject", json.dumps(dict(startupScene=self.scene)).encode())
        self.write("OpenWorkbench.cmd", package.LAUNCHER)
        self.write("LOCAL-USE.txt", package.USAGE.encode("utf-8-sig"))
        for name in ("AzureRender.exe", "glfw3.dll", "msvcp140.dll", "vcruntime140.dll"):
            self.write(Path("bin") / name, b"fixture")
        for name in package.PUBLIC:
            self.write(package.SHARE / "assets_public" / name, b"asset")
        for name in ("editor_ui", "inner_outline", "npr_light", "npr_subpass", "npr_dynamic"):
            self.write(package.SHARE / "shaders" / (name + ".frag.spv"), b"shader")
        notices = {}
        for name in build_game.REQUIRED_LICENSES:
            target = self.write(package.SHARE / "licenses" / name, name.encode())
            notices[name] = package.digest(target)
        metadata = dict(schemaVersion=1, platform="Windows", architecture="x64",
                        configuration="Release", noticeDigests=notices)
        self.write(package.SHARE / "runtime-build.json", json.dumps(metadata).encode())
        self.files = [dict(path=f.relative_to(self.root).as_posix(), source="fixture",
                           size=f.stat().st_size, sha256=package.digest(f))
                      for f in self.root.rglob("*") if f.is_file()]
        self.manifest()

    def write(self, name, data):
        target = self.root / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        return target

    def manifest(self):
        package.write_json(self.root / package.MANIFEST,
                           dict(schemaVersion=1, entry="OpenWorkbench.cmd",
                                usage="local-noncommercial", files=self.files))

    def with_exe(self):
        sources = {Path(item["path"]): item["source"] for item in self.files}
        sources[self.write("bin/vcomp140.dll", b"fixture").relative_to(self.root)] = "test"
        for name in study_launcher.ENTRIES:
            sources[self.write(name, b"MZ window").relative_to(self.root)] = "test"
        for variant in ("", "_samples", "_bindless", "_bindless_samples"):
            shader = package.SHARE / "shaders" / f"background{variant}.frag.spv"
            self.write(shader, b"background")
            sources[shader] = "test"
        package.write_inventory(self.root, sources)
        return sources

    def test_gui_package_includes_the_openmp_dependency_of_directxtex(self):
        sources = self.with_exe()
        del sources[Path("bin/vcomp140.dll")]
        package.write_inventory(self.root, sources)
        with self.assertRaisesRegex(ValueError, "vcomp140"):
            package.verify_package(self.root)

    def test_gui_entry_and_workbench_must_have_matching_bytes_and_four_shaders(self):
        sources = self.with_exe()
        package.verify_package(self.root)
        self.write("OpenStudy.exe", b"MZ different")
        package.write_inventory(self.root, sources)
        with self.assertRaisesRegex(ValueError, "launcher mismatch"):
            package.verify_package(self.root)
        self.write("OpenStudy.exe", b"MZ window")
        del sources[package.SHARE / "shaders/background_bindless.frag.spv"]
        package.write_inventory(self.root, sources)
        with self.assertRaisesRegex(ValueError, "Missing entries"):
            package.verify_package(self.root)

    def test_examiner_copy_is_opt_in_and_excludes_unlisted_and_user_files(self):
        with self.assertRaisesRegex(ValueError, "distribution rights"):
            study_launcher.assessor_copy(self.root, self.output.parent, False)
        self.with_exe()
        self.write("project/.azure/cache/demo", b"cache")
        self.write("project/notes.txt", b"private")
        self.write(package.SHARE / "captures/test.png", b"private")
        package.verify_package(self.root)
        manifest = package.read_json(self.root / package.MANIFEST)
        info = study_launcher.payload(self.root, manifest, self.output)
        lines = (self.output / "Study.index").read_text(encoding="utf-8").splitlines()
        expected = {entry["path"]: entry["sha256"] for entry in manifest["files"]
                    if entry["path"].startswith(("bin/", "share/", "project/"))}
        with zipfile.ZipFile(self.output / "Study.zip") as archive:
            self.assertEqual(set(archive.namelist()), set(expected) | {"ASSESSMENT.txt"})
            self.assertIn(b"examiners", archive.read("ASSESSMENT.txt"))
            self.assertEqual(info["files"], len(lines))
            self.assertEqual({line.split("\t")[1]: line.split("\t")[0] for line in lines[:-1]}, expected)

    def test_assessment_rechecks_content_and_rejects_cache_and_traversal(self):
        for path, message in (("project/.azure/x", "Unexpected"), ("project/../x", "Invalid"),
                              ("bin/AzureRender.exe", "changed")):
            with self.subTest(path=path), tempfile.TemporaryDirectory() as temp:
                manifest = {"files": [{"path": path, "sha256": "wrong"}]}
                with self.assertRaisesRegex(ValueError, message):
                    study_launcher.payload(self.root, manifest, Path(temp))

    def test_stage_beside_live_package_and_refuse_either_existing_destination(self):
        run = self.output.parent
        live = package.verify_package(self.root)
        self.enterContext(patch.object(package, "ROOT", self.root.parent))
        self.enterContext(patch.object(package, "DIST", self.root))
        self.enterContext(patch.object(package, "active_run", return_value=run))
        self.enterContext(patch.object(package, "budget"))
        self.enterContext(patch.object(package, "install_components", return_value={}))

        presentation = self.enterContext(patch.object(package, "apply_presentation"))
        files = {Path(row["path"]): (self.root / row["path"], "fixture")
                 for row in self.files if row["path"] not in ("OpenWorkbench.cmd", "LOCAL-USE.txt")}
        self.enterContext(patch.object(package, "release_files", return_value=(None, files)))
        with self.assertRaisesRegex(ValueError, "Refusing to overwrite"):
            package.pack(run)
        candidate = package.pack(run, stage_only=True)
        presentation.assert_called_once()
        stage = run / "npr-workbench"
        self.assertEqual(self.root.parent / candidate.pop("output"), stage)
        self.assertEqual(package.verify_package(stage), candidate)
        self.assertFalse((stage / "project/config/presentation.json").exists())
        self.assertEqual(candidate["editorSha256"], live["editorSha256"])
        with self.assertRaisesRegex(ValueError, "Refusing to overwrite"):
            package.pack(run, stage_only=True)
        self.assertEqual(package.verify_package(self.root), live)

    def test_generated_preferences_survive_but_extra_binaries_are_rejected(self):
        before = package.verify_package(self.root)
        self.write("project/.azure/workbench-editor/workspace.json", b"{}")
        self.write(package.SHARE / "captures/image.png", b"capture")
        self.assertEqual(before, package.verify_package(self.root))
        self.write("bin/unlisted.dll", b"extra")
        with self.assertRaisesRegex(ValueError, "Unexpected files"):
            package.verify_package(self.root)

    def staged_update(self):
        run = self.output.parent
        self.enterContext(patch.object(package, "DIST", self.root))
        self.enterContext(patch.object(package, "active_run", return_value=run))
        self.enterContext(patch.object(package, "budget"))
        stage = run / "npr-workbench"
        shutil.copytree(self.root, stage)
        (stage / "bin/AzureRender.exe").write_bytes(b"updated editor")
        (stage / package.SHARE / "shaders/extra.spv").write_bytes(b"added shader")
        self.write("OpenWorkbench.cmd", b"previous launcher")
        self.write("project/config/presentation.json", b"obsolete")
        for directory in (stage, self.root):
            document = package.read_json(directory / package.MANIFEST)
            document["presentation"] = "upright-lines"
            document["files"] = [dict(path=p.relative_to(directory).as_posix(), source="fixture",
                                      size=p.stat().st_size, sha256=package.digest(p))
                                 for p in directory.rglob("*") if p.is_file() and p.name != package.MANIFEST]
            package.write_json(directory / package.MANIFEST, document)
        return run

    def test_refresh_only_updates_verified_inventory_and_retains_user_files(self):
        run = self.staged_update()
        preserved = [self.write(name, b"mine") for name in ("captures/image.png", "project/.azure/layout.ini",
                                                           "project/assets/my-scene.azurelevel")]
        unchanged = (self.root / "bin/glfw3.dll").stat()
        result = package.refresh(run)
        self.assertEqual(result["updated"], 4)  # editor, launcher, added shader and retired startup
        self.assertEqual((self.root / "bin/glfw3.dll").stat().st_ino, unchanged.st_ino)
        self.assertFalse((self.root / "project/config/presentation.json").exists())
        self.assertTrue(all(path.read_bytes() == b"mine" for path in preserved))
        self.assertEqual(package.verify_package(self.root), package.verify_package(run / "npr-workbench"))
        self.assertEqual(package.refresh(run)["updated"], 0)

    def test_refresh_rejects_edited_managed_files_and_unlisted_collisions(self):
        run = self.staged_update()
        old = (self.root / "OpenWorkbench.cmd").read_bytes()
        self.write(package.SHARE / "shaders/extra.spv", b"mine")
        with self.assertRaisesRegex(ValueError, "unlisted"):
            package.refresh(run)
        self.write("bin/AzureRender.exe", b"edited")
        with self.assertRaisesRegex(ValueError, "File changed"):
            package.refresh(run)
        self.assertEqual((self.root / "OpenWorkbench.cmd").read_bytes(), old)

    def test_refresh_cannot_retire_a_user_scene_even_if_listed(self):
        run = self.staged_update()
        scene = self.write("project/assets/user.azurelevel", b"my scene")
        old = package.read_json(self.root / package.MANIFEST)
        old["files"].append(dict(path=scene.relative_to(self.root).as_posix(), source="fixture",
                                 size=scene.stat().st_size, sha256=package.digest(scene)))
        package.write_json(self.root / package.MANIFEST, old)
        with self.assertRaisesRegex(ValueError, "Refusing to remove a project file"):
            package.refresh(run)
        self.assertEqual(scene.read_bytes(), b"my scene")

    def test_refresh_rolls_back_all_changes_if_publication_check_fails(self):
        run = self.staged_update()
        before = {path: package.digest(path) for path in self.root.rglob("*") if path.is_file()}
        verify = package.verify_package

        def fail_after_install(path):
            if path == self.root:
                self.assertEqual((path / "bin/AzureRender.exe").read_bytes(), b"updated editor")
                raise ValueError("simulated failure")
            return verify(path)

        with patch.object(package, "verify_package", side_effect=fail_after_install):
            with self.assertRaisesRegex(ValueError, "simulated failure"):
                package.refresh(run)
        self.assertEqual(before, {path: package.digest(path) for path in self.root.rglob("*") if path.is_file()})

    def test_no_escape_duplicate_or_device_names(self):
        for name in ("../file", "C:/file", "bin//f", "bin/./f", "bin/con.txt", "bin/f.", "bin/f:stream"):
            with self.subTest(name=name), self.assertRaises(ValueError):
                package.relative(name)
        self.files.append({**self.files[0], "path": self.files[0]["path"].upper()})
        self.manifest()
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            package.verify_package(self.root)

    def test_same_size_corruption_and_external_hardlinks(self):
        editor = self.write("bin/AzureRender.exe", b"changed")
        with self.assertRaisesRegex(ValueError, "File changed"):
            package.verify_package(self.root)
        editor.write_bytes(b"fixture")
        (self.root.parent / "alias").hardlink_to(editor)
        with self.assertRaisesRegex(ValueError, "File changed"):
            package.verify_package(self.root)

    def receipt(self, *, frames=32, timings=(1., 2.), exit_code=0, event="", resource_root=None):
        graph = dict(schemaVersion=2, submission=frames, executionOrder=[0, 1],
                     passes=[dict(id=i, name=str(i), position=i) for i in range(2)],
                     groups=[dict(mode="subpassGroup", members=[0, 1])])
        panels = ("viewport", "render-graph", "environment", "inspector",
                  "animation", "workbench-presets", "npr-study")
        workspace = dict(version=4, preset="workbench", uiErrors=[], dirty=False,
                         project=dict(path=str(self.project)), widgets=["graph.canvas", "viewport.image"],
                         panels={name: dict(open=True, docked=True) for name in panels},
                         settings={"editor.language": dict(value=1), "editor.scale": dict(value=.82)})
        report = dict(editorWorkspace=workspace, nprStudy=dict(active=True, scene=self.scene),
                      renderTelemetry=dict(graph=graph, submission=frames, path="Subpasses", passMs=timings))
        runtime, log = self.output / "runtime.json", self.output / "editor.log"
        resources = self.output / "resources.log"
        share = (resource_root or self.root) / package.SHARE
        resources.write_text("".join(f"{label}: {share / path}\n" for label, path in package.RESOURCE_PATHS.items()),
                             encoding="utf-8")
        package.write_json(runtime, report)
        log.write_text(f"{event}\nRendered frames: {frames}\nAllocator after unload: buffers=0 images=0\n")
        package.write_json(self.output / "launch.json", dict(
            schemaVersion=1, package=str(self.root), before=package.verify_package(self.root),
            exitCode=exit_code, runtimeSha256=package.digest(runtime), logSha256=package.digest(log),
            resourcesSha256=package.digest(resources)))

    def test_launch_evidence_is_bound_to_runtime_log_and_inventory(self):
        self.receipt()
        report = package.check_launch(self.root, self.output)
        self.assertEqual(report["measuredPasses"], 2)
        self.assertEqual(report, package.check_launch(self.root, self.output))
        (self.output / "editor.log").write_text("other process")
        with self.assertRaisesRegex(ValueError, "evidence changed"):
            package.check_launch(self.root, self.output)
        self.receipt()
        self.write("bin/AzureRender.exe", b"changed")
        with self.assertRaisesRegex(ValueError, "File changed"):
            package.check_launch(self.root, self.output)

    def test_incomplete_launch_has_no_success_receipt(self):
        for options, message in ((dict(frames=31), "every smoke frame"), (dict(exit_code=1), "unsuccessful"),
                                 (dict(timings=[1., -1.]), "Missing timestamp")):
            with self.subTest(options=options):
                self.receipt(**options)
                with self.assertRaisesRegex((ValueError, RuntimeError), message):
                    package.check_launch(self.root, self.output)
                self.assertFalse((self.output / "check.json").exists())

    def test_successful_exit_with_shader_fallback_is_not_a_clean_launch(self):
        self.receipt(event="Lit surface fallback: No mapping for the Unicode character exists")
        with self.assertRaisesRegex(ValueError, "Lit surface fallback"):
            package.check_launch(self.root, self.output)
        self.assertFalse((self.output / "check.json").exists())

    def test_moved_installation_cannot_fall_back_to_another_resource_tree(self):
        self.receipt(resource_root=self.root.parent / "Other")
        with self.assertRaisesRegex(ValueError, "Unexpected resource location"):
            package.check_launch(self.root, self.output)
        self.assertFalse((self.output / "check.json").exists())


if __name__ == "__main__":
    unittest.main()
