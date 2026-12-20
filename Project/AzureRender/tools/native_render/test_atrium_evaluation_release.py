"""Verify the launch boundary, active camera, motion and timing gates."""
import copy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from .atrium_evaluation_entry import arguments, check_state, digest, environment, project_mounts, valid_key, validate_files
from .atrium_evaluation_release import command_file, gameplay, leaf, measured_environment, percentile


class EvaluationTests(unittest.TestCase):
    def test_rooted_and_ambiguous_paths(self):
        for name in ("C:/bin/x", "/bin/x", "neutral", "neutral/../config", "project//a",
                     "bin/dir./exe", "bin/x:y", "bin\\..\\a", "extra/a"):
            self.assertFalse(valid_key(name), name)
        self.assertTrue(valid_key("neutral/shaders/alpha.spv"))
        for name in ("../out", "bin/extra", "a\\b", "", "x.exe", "C:"):
            with self.assertRaises(ValueError):
                leaf(name)

    def test_manifest_preserves_hashes_and_rejects_duplicates(self):
        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            entries = {}
            for name in ("neutral/launch.py", "neutral/Launch-Atrium.cmd", "bin/AzurePlayer.exe",
                         "neutral/evaluation.json", "project/neutral.azureproject",
                         "project/neutral/playable.azurelevel"):
                p = root / name
                p.parent.mkdir(parents=True, exist_ok=True)
                p.write_bytes(b'{"mounts":[{"path":"empty"}]}' if name.endswith(".azureproject") else name.encode())
                entries[name] = digest(p)
            manifest = dict(schemaVersion=1, files=entries)
            with self.assertRaisesRegex(ValueError, "Missing project mount"):
                validate_files(root, manifest)
            project_mounts(root, create=True)
            validate_files(root, manifest)
            entries["bin/azureplayer.exe"] = entries["bin/AzurePlayer.exe"]
            with self.assertRaises(ValueError):
                validate_files(root, manifest)
            del entries["bin/azureplayer.exe"]
            p.write_bytes(b"modified")
            with self.assertRaises(ValueError):
                validate_files(root, manifest)

    def test_invalid_mount_stops_before_creating_directories(self):
        with TemporaryDirectory() as temp:
            root = Path(temp)
            project = root / "project"
            project.mkdir()
            (project / "neutral.azureproject").write_bytes(
                b'{"mounts":[{"path":"safe"},{"path":"../outside"}]}')
            with self.assertRaisesRegex(ValueError, "Invalid mount path"):
                project_mounts(root, create=True)
            self.assertFalse((project / "safe").exists())
            self.assertFalse((root / "outside").exists())

    def test_standalone_mode_separates_smoke_flags(self):
        root = Path("evaluation")
        common = arguments(root, root / "play", False)
        self.assertTrue({"1920", "1080", "runtime.maxFrameRate=60", "--disable-parallel-recording"}
                        .issubset(common))
        for opt in ("--fixed-frame-step", "--headless", "--smoke-frames", "--game-actions", "--capture-fps"):
            self.assertNotIn(opt, common)
        check = arguments(root, root / "play", True)
        self.assertEqual(check[:len(common)], common)
        self.assertEqual(check[check.index("--smoke-frames")+1], "36")
        self.assertFalse(any(word.startswith("--qa-") for word in check))

    def test_session_scoped_controls(self):
        prior = {"PATH": "existing", "AZURE_RENDER_POSE_TRACE": "probe.json",
                 "AZURERENDER_PIPELINE_CHECKPOINTS": "1", "AZURERENDER_CAPTURE_WRITERS": "2"}
        env = environment(Path("bin"), Path("temp"), "quadratic", prior)
        self.assertNotIn("AZURE_RENDER_POSE_TRACE", env)
        self.assertNotIn("AZURERENDER_PIPELINE_CHECKPOINTS", env)
        self.assertNotIn("AZURERENDER_CAPTURE_WRITERS", env)
        self.assertEqual(prior["PATH"], "existing")
        self.assertEqual(env["AZURERENDER_TEMPORAL_CENTERING"], "quadratic")
        with self.assertRaises(ValueError):
            environment(Path("bin"), Path("temp"), "garbage", prior)

    def test_material_capacity_is_local_and_measured(self):
        key = "AZURERENDER_INDEXED_MATERIAL_RESERVE"
        prior = {"PATH": "existing", key: "44", "AZURE_LOCAL_STOP_AT": "32"}
        base = environment(Path("bin"), Path("tmp"), "0", prior)
        self.assertNotIn(key, base)
        self.assertNotIn("AZURE_LOCAL_STOP_AT", base)
        measured = environment(Path("bin"), Path("tmp"), "0", prior, 800)
        self.assertEqual(measured[key], "800")
        self.assertEqual(prior[key], "44")
        for invalid in (False, -1, "800", 16385):
            with self.assertRaises(ValueError):
                environment(Path("bin"), Path("tmp"), "0", prior, invalid)

    def test_measured_environment_rejects_settings_drift(self):
        end = "Allocator after unload: buffers=0 images=0"
        log = "[render] Indexed material capacity: 800\n"+end
        self.assertEqual(measured_environment({}, "a", "b", [end, end]), "0")
        inputs = {"capacity": 800}
        self.assertEqual(measured_environment(inputs, "Quadratic", "Quadratic", [log, log]), "quadratic")
        for logs in ([end, log], [log, log.replace("800", "8000")], [log, log+"\nVUID-x"]):
            with self.assertRaises(ValueError):
                measured_environment(inputs, "a", "b", logs)
        with self.assertRaises(ValueError):
            measured_environment(inputs, "Center", "b", [log, log])

    def test_exact_frame_window(self):
        seq = [100]*300+[4.0]*455+[8.0]+[80]*24
        self.assertEqual(percentile(seq), 8.)
        for invalid in (seq[:-1], seq+[0.], seq[1:]+[float("nan")], seq[1:]+[-1.]):
            with self.assertRaises(ValueError):
                percentile(invalid)

    def test_check_every_pose(self):
        joints = [dict(chain=f"chain-{i}", displacement=0.) for i in range(15)]
        runtime = dict(presentationErrors=0, scriptErrors=0, routeFrames=[
            dict(frame=i+1, loadError="", scriptErrors=0, presentationErrors=0, camera=[1., 2., 3.],
                 animations=[dict(node="hero", springBones=dict(joints=copy.deepcopy(joints)))])
            for i in range(36)])
        check_state(runtime, 36)
        for k, value in (("loadError", "bad"), ("frame", 1), ("camera", [0., float("inf"), 3.])):
            bad = copy.deepcopy(runtime)
            bad["routeFrames"][4][k] = value
            with self.assertRaises(ValueError):
                check_state(bad, 36)
        runtime["routeFrames"][21]["animations"][0]["springBones"]["joints"].pop()
        with self.assertRaises(ValueError):
            check_state(runtime, 36)

    def test_requires_interactive_camera_and_full_rig(self):
        nodes = [dict(id=str(i), components={"azure.rigid-body": {}}) for i in range(109)]
        for n in nodes[:11]:
            n["components"]["azure.animator"] = {}
        nodes[0]["components"]["azure.indirect-light-grid"] = {}
        nodes[1]["components"]["azure.planar-reflector"] = {}
        nodes[0].update(id="hero")
        nodes[0]["components"].update({"azure.script": {"data": {"asset": "assets:/review-focus.lua"}},
                                        "azure.indirect-light-blocker": {}})
        nodes.append({"id": "camera", "components": {"azure.third-person-camera": {},
                                                      "azure.camera": {"data": {"enabled": False}}}})
        scene = dict(nodes=nodes, renderSettings={}, lights=[{"enabled": True} for _ in range(18)])
        gameplay(scene)
        for kind in ("lights", "nodes"):
            bad = copy.deepcopy(scene)
            bad[kind].pop(2)
            with self.assertRaises(ValueError):
                gameplay(bad)
        scene["renderSettings"]["sourceJitterPixels"] = [.5, 0]
        with self.assertRaises(ValueError):
            gameplay(scene)

    def test_batch_uses_absolute_interpreter(self):
        with TemporaryDirectory() as tmp:
            file = Path(tmp) / "python.exe"
            file.touch()
            if str(file.resolve()).isascii():
                self.assertIn(str(file.resolve()).encode(), command_file(file))
            unknown = Path(tmp) / "other.exe"
            unknown.touch()
            with self.assertRaises(ValueError):
                command_file(unknown)


if __name__ == "__main__":
    unittest.main()
