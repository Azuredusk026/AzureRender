"""Exercise capture evidence integrity using temporary byte fixtures without a GPU."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from gpu_capture_prefix import CapturePrefix, digest


class CapturePrefixTests(unittest.TestCase):
    def setUp(self):
        self.enterContext(patch.dict(os.environ, AZURE_CAPTURE_PREFIX="",
                                     AZURE_CAPTURE_PREFIX_SHA256="", VK_INSTANCE_LAYERS=""))
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory())).resolve()
        self.program = self.write("player.bin")
        self.library = self.write("decoder.dll")
        self.shader = self.write("shaders/example.frag.spv")
        self.script = self.write("suite.py")
        self.batch = self.write("gpu_capture_batch.py")
        self.plan = ["indexed", "fixed", "last"]
        self.options = dict(diagnostics=True, workers=2, cases=[("sample", 1)])

    def write(self, name):
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(str(name).encode())
        return path

    def segment(self, count=0):
        return CapturePrefix(self.program, self.script, self.plan, self.options, count)

    def fixture(self, name):
        folder = self.root / name
        for item in ("input.bin", "player.log", "runtime.json", "captures/azureplayer.log.jsonl",
                     "frames/capture_manifest.json", "frames/gpu_capabilities.json",
                     "frames/frame_000000.png", "frames/frame_000001.png"):
            self.write(Path(name) / item)
        command = [str(self.program), "--capture-frames", "2", "--runtime-report", str(folder / "runtime.json")]
        return name, folder, command, {"input.bin": digest(folder / "input.bin")}, 0

    def use(self, path):
        os.environ.update(AZURE_CAPTURE_PREFIX=str(path), AZURE_CAPTURE_PREFIX_SHA256=digest(path))

    def publish(self):
        stage = self.segment(1)
        self.job = self.fixture("indexed")
        stage.collect(*self.job, definition={"pixel": [32, 64]})
        stage.finish(self.root, self.plan[:1])
        self.manifest = self.root / "prefix.json"
        self.use(self.manifest)

    def test_cube_replay_regenerates_inputs_and_compares_both_descriptors(self):
        from PIL import Image
        import numpy as np
        import subprocess
        import test_cube_probe_gpu as cube

        def launch(argv, **kwargs):
            output = Path(argv[argv.index("--capture-dir") + 1])
            backend = "fixed" if "--disable-bindless" in argv else "indexed"
            output.mkdir()
            (output / "capture_manifest.json").write_text("{}")
            (output / "gpu_capabilities.json").write_text("{}")
            (output.parent / "runtime.json").write_text('{"scriptErrors":[],"presentationErrors":[]}')
            linear = np.array(json.loads((output.parent / "expected.json").read_text())["expectedLinearRgb"])
            encoded = np.where(linear <= .0031308, linear * 12.92, 1.055 * linear ** (1 / 2.4) - .055)
            frame = np.zeros((128, 128, 3), dtype=np.uint8)
            frame[62:66, 62:66] = np.rint(np.clip(encoded, 0, 1) * 255)
            Image.fromarray(frame).save(output / "frame_000000.png")
            log = f"Character texture access: {backend}\nAllocator after unload: buffers=0 images=0"
            return subprocess.CompletedProcess(argv, 0, log.encode(), b"")

        first, last = self.root / "first", self.root / "last"
        with patch.object(cube, "case_definitions", return_value=cube.case_definitions()[:1]), \
                patch("project_capture.subprocess.run", side_effect=launch) as player:
            cube.run(self.program, first, stage=1)
            self.assertEqual(json.loads((first / "summary.json").read_text())["status"], "staged")
            player.assert_called_once()
            self.use(first / "prefix.json")
            player.reset_mock()
            original = cube.author_flat_normal

            def changed(folder):
                original(folder)
                asset = folder / "assets/surface.gltf"
                asset.write_bytes(asset.read_bytes() + b" ")

            with patch.object(cube, "author_flat_normal", side_effect=changed):
                with self.assertRaisesRegex(ValueError, "Regenerated project inputs differ"):
                    cube.run(self.program, self.root / "changed")
            player.assert_not_called()
            cube.run(self.program, last)
            player.assert_called_once()
            self.assertIn("--disable-bindless", player.call_args.args[0])
            report = json.loads((last / "summary.json").read_text())
            self.assertEqual((report["status"], len(report["cases"]), report["backendMaximumByteDelta"]),
                             ("passed", 2, 0))

    def test_cube_smoke_rejects_staged_evidence(self):
        import test_cube_probe_gpu as cube

        with self.assertRaisesRegex(ValueError, "full suite"):
            cube.run(self.program, self.root / "smoke", smoke=True, stage=1)

    def test_layer_prefix_regenerates_the_scene_and_rejects_drift(self):
        from PIL import Image
        import subprocess
        import test_unlit_texture_layers_gpu as layers

        def launch(argv, **kwargs):
            frames = Path(argv[argv.index("--capture-dir") + 1])
            self.assertEqual(Path(argv[argv.index("--project") + 1]).parent, frames.parent)
            frames.mkdir()
            (frames / "capture_manifest.json").write_text(json.dumps(dict(
                materialSurfaceProfileLayoutVersion=layers.MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION,
                cameraUniformBytes=layers.CAMERA_UNIFORM_BYTES, unlitFrameLayoutVersion=1,
                qaCameraPosition=[0, 0, 3])))
            (frames / "gpu_capabilities.json").write_text("{}")
            (frames.parent / "runtime.json").write_text('{"scriptErrors":[],"presentationErrors":[]}')
            Image.new("RGB", (128, 128)).save(frames / "frame_000000.png")
            return subprocess.CompletedProcess(argv, 0, b"Allocator after unload: buffers=0 images=0", b"")

        first = self.root / "first"
        with patch("project_capture.subprocess.run", side_effect=launch) as player:
            layers.run(self.program, first, stage=1)
            player.assert_called_once()
        self.assertFalse((first / "summary.json").exists())
        self.use(first / "prefix.json")
        component = layers.component
        with patch.object(layers, "component", side_effect=lambda *args: dict(component(*args), version=100)), \
                patch("project_capture.subprocess.run") as player:
            with self.assertRaisesRegex(ValueError, "Regenerated project inputs differ"):
                layers.run(self.program, self.root / "next", stage=2)
            player.assert_not_called()

    def test_layer_prefix_requires_the_whole_plan(self):
        import test_unlit_texture_layers_gpu as layers

        with self.assertRaisesRegex(ValueError, "full suite"):
            layers.run(self.program, self.root / "partial", selected=["base"], stage=1)

    def test_project_capture_rechecks_regenerated_inputs_and_command(self):
        from project_capture import capture_project

        name, folder, _, inputs, _ = self.fixture("indexed")

        def command(directory):
            return [str(self.program), "--project", str(directory / "input.bin"),
                    "--capture-dir", str(directory / "frames"), "--capture-frames", "2",
                    "--runtime-report", str(directory / "runtime.json")]

        stage = self.segment(1)
        stage.collect(name, folder, command(folder), inputs, 0)
        stage.finish(self.root, self.plan[:1])
        self.use(self.root / "prefix.json")
        fresh = self.root / "next" / name
        fresh.mkdir(parents=True)
        source = fresh / "input.bin"
        source.write_bytes((folder / "input.bin").read_bytes())
        final = self.segment()
        with patch("project_capture.subprocess.run", side_effect=AssertionError("Unexpected launch")):
            root, argv, code, log = capture_project(final, fresh, command(fresh))
            self.assertEqual((root, argv, code), (folder, command(folder), 0))
            self.assertEqual(log, (folder / "player.log").read_text())
            with self.assertRaisesRegex(ValueError, "command"):
                capture_project(final, fresh, command(fresh) + ["--disable-bindless"])
            with self.assertRaisesRegex(ValueError, "Player differs"):
                capture_project(final, fresh, [str(self.library), *command(fresh)[1:]])
            with self.assertRaises(ValueError):
                capture_project(final, fresh, command(folder))
            source.write_bytes(b"different")
            with self.assertRaisesRegex(ValueError, "Regenerated"):
                capture_project(final, fresh, command(fresh))

    def test_project_capture_records_a_failed_launch_without_publishing(self):
        from project_capture import capture_project

        fresh = self.root / "indexed"
        self.write("indexed/input.bin")
        argv = [str(self.program), "--project", str(fresh / "input.bin"),
                "--capture-dir", str(fresh / "frames"), "--capture-frames", "1"]
        prefix = self.segment(1)
        with patch("project_capture.subprocess.run") as launch:
            launch.return_value.returncode = 5
            launch.return_value.stdout = b"out"
            launch.return_value.stderr = b"error"
            with self.assertRaisesRegex(ValueError, "did not complete"):
                capture_project(prefix, fresh, argv)
        self.assertEqual((fresh / "player.log").read_bytes(), b"outerror")
        self.assertFalse((self.root / "prefix.json").exists())
        self.assertEqual(prefix.prefix, [])

    def test_default_runs_without_prefetch_or_manifest(self):
        prefix = CapturePrefix(None, self.script, self.plan, {})
        self.assertFalse(prefix.enabled)
        self.assertEqual(prefix.folder("indexed", self.root), self.root)
        prefix.finish(self.root, self.plan)
        self.assertFalse((self.root / "prefix.json").exists())

    def test_chain_keeps_source_locations_and_requires_complete_final_order(self):
        self.publish()
        second = self.segment(2)
        second.collect(*self.job)
        second.collect(*self.fixture("fixed"))
        folder = self.root / "second"
        folder.mkdir()
        second.finish(folder, self.plan[:2])
        saved = folder / "prefix.json"
        self.assertEqual(json.loads(saved.read_bytes())["parent"], digest(self.manifest))
        self.use(saved)
        final = self.segment()
        self.assertEqual(final.folder("indexed", folder), self.root / "indexed")
        self.assertEqual(final.folder("last", folder), folder)
        self.assertEqual(final.load("indexed", self.job[2])["definition"], {"pixel": [32, 64]})
        for invalid in (self.plan[:-1], self.plan[::-1], self.plan + ["last"]):
            with self.subTest(plan=invalid), self.assertRaises(ValueError):
                final.finish(folder, invalid)
        final.finish(folder, self.plan)

    def test_invalid_plan_and_empty_work(self):
        for count in (-1, 3, 4, True, 1.5):
            with self.subTest(count=count), self.assertRaises(ValueError):
                self.segment(count)
        for plan in (["a", "a"], ["a", "../b"], ["a", "."]):
            with self.subTest(plan=plan), self.assertRaises(ValueError):
                CapturePrefix(self.program, self.script, plan, self.options, 1)
        self.publish()
        with self.assertRaises(ValueError):
            self.segment(1)

    def test_incomplete_or_failed_job_cannot_publish(self):
        stage = self.segment(1)
        job = self.fixture("indexed")
        with self.assertRaises(ValueError):
            stage.collect(*job[:-1], 1)
        with self.assertRaises(ValueError):
            stage.collect(*self.fixture("fixed"))
        with self.assertRaises(ValueError):
            stage.finish(self.root, [])
        self.assertFalse((self.root / "prefix.json").exists())

    def test_requires_both_manifest_and_correct_digest(self):
        self.publish()
        for key in ("AZURE_CAPTURE_PREFIX", "AZURE_CAPTURE_PREFIX_SHA256"):
            with self.subTest(key=key), patch.dict(os.environ, {key: ""}), self.assertRaises(ValueError):
                self.segment()
        self.manifest.write_bytes(self.manifest.read_bytes() + b" ")
        with self.assertRaises(ValueError):
            self.segment()

    def test_program_library_shader_and_scripts_are_bound(self):
        self.publish()
        active = self.segment()
        for path in (self.program, self.library, self.shader, self.script, self.batch):
            with self.subTest(path=path):
                original = path.read_bytes()
                path.write_bytes(original + b"!")
                with self.assertRaises(ValueError):
                    self.segment()
                with self.assertRaises(ValueError):
                    active.finish(self.root, self.plan)
                path.write_bytes(original)

    def test_launch_plan_and_environment_are_bound(self):
        self.publish()
        with self.assertRaises(ValueError):
            self.segment().load("indexed", self.job[2] + ["--extra"])
        with patch.dict(os.environ, VK_INSTANCE_LAYERS="changed"), self.assertRaises(ValueError):
            self.segment()
        with self.assertRaises(ValueError):
            CapturePrefix(self.program, self.script, self.plan[::-1], self.options)
        self.options["workers"] += 1
        with self.assertRaises(ValueError):
            self.segment()

    def test_each_input_frame_and_diagnostic_is_rechecked(self):
        self.publish()
        active = self.segment()
        for path in sorted(p for p in self.job[1].rglob("*") if p.is_file()):
            with self.subTest(path=path):
                original = path.read_bytes()
                path.write_bytes(original + b"!")
                with self.assertRaises(ValueError):
                    active.load("indexed", self.job[2])
                with self.assertRaises(ValueError):
                    active.finish(self.root, self.plan)
                path.write_bytes(original)
        self.write("indexed/frames/frame_000002.png")
        with self.assertRaises(ValueError):
            active.load("indexed", self.job[2])

    def test_missing_frame_or_outside_input_is_rejected(self):
        stage = self.segment(1)
        name, folder, command, _, code = self.fixture("indexed")
        with self.assertRaises(ValueError):
            stage.collect(name, folder, command, {"../player.bin": digest(self.program)}, code)
        (folder / "frames/frame_000000.png").unlink()
        with self.assertRaises(ValueError):
            stage.collect(name, folder, command, {}, code)


if __name__ == "__main__":
    unittest.main()
