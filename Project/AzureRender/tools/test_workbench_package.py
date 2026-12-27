"""Exercise the local workbench inventory and launch checks without private inputs or a GPU."""
import json
from pathlib import Path
import runpy
import shutil
import tempfile
import unittest
from unittest.mock import patch

import build_game
import package_render_workbench as package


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
            actions = package.presentation_actions(study)
            self.assertEqual([action["frame"] for action in actions], [1, 2, 2, 3, 3, 4])
            self.assertEqual([action["parameters"]["path"] for action in actions[::2]],
                             [study["scenes"][i]["file"] for i in (1, 2, 0)])
            self.assertTrue(all(action["operation"] == "animation.expression.preview"
                                and action["parameters"] == {"node": "hero", "name": "PortraitBalance"}
                                for action in actions[1::2]))
            with self.assertRaisesRegex(ValueError, "Animation contract"):
                verify(project)
            for level in (project / "assets").glob("*.azurelevel"):
                settings = package.read_json(level)["renderSettings"]
                self.assertTrue(settings["background"])
                self.assertEqual(settings["skyMode"], 2)
                self.assertEqual(settings["vignetteStrength"], 0)
            shader = preview["shader_variant"](preview["SHADER_SOURCE"].read_text(encoding="utf-8"))
            self.assertIn("depth < 0.0 ? wall : floorColor", shader)
            self.assertNotIn("softbox", shader)
        self.assertEqual(preview["source_identity"](), original)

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
        self.write(package.SHARE / "shaders/editor_ui.frag.spv", b"shader")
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

    def test_stage_beside_live_package_and_refuse_either_existing_destination(self):
        run = self.output.parent
        live = package.verify_package(self.root)
        self.enterContext(patch.object(package, "ROOT", self.root.parent))
        self.enterContext(patch.object(package, "DIST", self.root))
        self.enterContext(patch.object(package, "active_run", return_value=run))
        self.enterContext(patch.object(package, "budget"))
        self.enterContext(patch.object(package, "install_components", return_value={}))

        def configure(stage, run, sources):
            study = package.read_json(stage / "project/npr-study.json")
            package.write_json(stage / package.STARTUP, package.presentation_actions(study))
            sources[package.STARTUP] = "fixture"

        presentation = self.enterContext(patch.object(package, "apply_presentation", side_effect=configure))
        files = {Path(row["path"]): (self.root / row["path"], "fixture")
                 for row in self.files if row["path"] not in ("OpenWorkbench.cmd", "LOCAL-USE.txt")}
        files[Path("project/npr-study.json")] = (package.STUDY / "npr-study.json", "fixture")
        self.enterContext(patch.object(package, "release_files", return_value=(None, files)))
        with self.assertRaisesRegex(ValueError, "Refusing to overwrite"):
            package.pack(run)
        candidate = package.pack(run, stage_only=True)
        presentation.assert_called_once()
        stage = run / "npr-workbench"
        self.assertEqual(self.root.parent / candidate.pop("output"), stage)
        self.assertEqual(package.verify_package(stage), candidate)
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
