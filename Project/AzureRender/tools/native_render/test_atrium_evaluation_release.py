"""Verify the launch boundary, active camera, motion and timing gates."""
import copy
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from .atrium_evaluation_entry import arguments, check_state, digest, environment, project_mounts, valid_key, validate_files
from .atrium_evaluation_release import command_file, gameplay, leaf, measured_environment, percentile
from . import atrium_evaluation_release as release


class EvaluationTests(unittest.TestCase):
    def test_timing_is_separate_from_screenshots_and_probes(self):
        command = ["player", "--fixed-frame-step", "--capture-fps", "60", "--smoke-frames", "780",
                   "--disable-parallel-recording", "--set", "runtime.maxFrameRate=60"]
        release.verify_timed_command(command)
        for option in ("--capture-dir", "--screenshot", "--capture-frames=1", "--validation-script",
                       "--validation-report=report", "--qa-camera", "--gpu-pass-timing", "--capture-fps"):
            with self.subTest(option=option), self.assertRaises(ValueError):
                release.verify_timed_command([*command, option, "file"])
        for altered in (command[2:], [*command, "--smoke-frames=780"], [*command, "--capture-fps"],
                        [*command[:3], "30", *command[4:]], [None], {}):
            with self.assertRaises(ValueError):
                release.verify_timed_command(altered)

    def test_power_receipts_catch_a_mid_capture_disconnect(self):
        with TemporaryDirectory() as folder:
            final = Path(folder) / "example-process.log"
            legacy = dict(graph=release.TURN_GRAPH, ac=True)
            release.validate_power(legacy, final)
            blink = dict(legacy, graph=release.BLINK_GRAPH)
            for item in (blink, dict(legacy, history="fixed"), dict(legacy, ac=1)):
                with self.assertRaises(ValueError):
                    release.validate_power(item, final)
            for log in ("", "end AC False", "end AC False\nend AC True", "end AC True\nend AC True"):
                final.write_text(log, encoding="utf-8")
                with self.assertRaises(ValueError):
                    release.validate_power(blink, final)
            final.write_text("warm\nend AC True\n", encoding="utf-8")
            release.validate_power(blink, final)
            with self.assertRaises(ValueError):
                release.validate_power(dict(blink, ac=False), final)

    def test_blink_graph_has_its_own_asset_and_controller(self):
        blink = dict(graph=release.BLINK_GRAPH, script=release.BLINK_SCRIPT)
        self.assertEqual(release.motion_profile(blink),
                         (release.BLINK_SCRIPT, release.BLINK_MODEL, release.TURN_ROUTE))
        for script in (None, release.FOCUS, release.TURN_SCRIPT):
            with self.assertRaises(ValueError):
                release.motion_profile(dict(blink, script=script))
        with self.assertRaises(ValueError):
            release.motion_profile(dict(blink, graph=release.TURN_GRAPH))

    def test_archived_controller_is_pinned_to_timed_run(self):
        from unittest.mock import patch
        with TemporaryDirectory() as folder:
            root = Path(folder)
            script = root / "perf-input.lua"
            script.write_bytes(b"original")
            with patch.object(release, "BLINK_SCRIPT", digest(script)):
                self.assertEqual(release.controller_file(root, "perf", root, release.BLINK_SCRIPT), script)
                script.write_bytes(b"changed")
                with self.assertRaises(ValueError):
                    release.controller_file(root, "perf", root, release.BLINK_SCRIPT)

    def test_measured_switches_do_not_leak_between_sessions(self):
        prior = {"PATH": "bin", "AZURERENDER_PROJECTED_TEMPORAL": "cycle",
                 "azurerender_projected_pattern": "bottom", "AZURERENDER_LEVEL_PIXEL_JOBS": "1",
                 "AZURERENDER_SCREEN_OCCLUSION": "fine"}
        plain = environment(Path("bin"), Path("tmp"), "0", prior)
        self.assertFalse(set(prior).intersection(plain) - {"PATH"})
        tuning = {"AZURERENDER_PROJECTED_GRID": "packed", "AZURERENDER_PROJECTED_SEED": "42",
                  "AZURERENDER_SCREEN_OCCLUSION": "balanced", "AZURERENDER_GLTF_IMAGE_JOBS": "1"}
        selected = environment(Path("bin"), Path("tmp"), "0", prior, inputs=dict(tuning=tuning, history="fixed"))
        self.assertEqual(selected["AZURERENDER_PROJECTED_TEMPORAL"], "1")
        self.assertNotIn("AZURERENDER_LEVEL_PIXEL_JOBS", selected)
        self.assertTrue(tuning.items() <= selected.items())
        self.assertNotIn("AZURERENDER_PROJECTED_TEMPORAL", tuning)

    def test_reject_diagnostic_or_unmeasured_configuration(self):
        for options in ({"history": "cycle"}, {"tuning": {"PATH": "other"}}, {"tuning": []},
                        {"tuning": {"AZURERENDER_PROJECTED_SEED": 42}}, {"displaySettings": None},
                        {"displaySettings": ["render.bloomPyramidLevels=6"]},
                        {"tuning": {"AZURERENDER_SCREEN_OCCLUSION": "unsupported"}}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                release.measured_switches(options)

    def test_display_settings_match_in_interactive_and_smoke_mode(self):
        selected = dict(displaySettings=["render.bloomPyramidLevels=6", "render.bloomSpread=0.41",
                                         "render.bloomScattering=true"])
        for mode in (True, False):
            cmd = arguments(Path("project"), Path("tmp"), mode, inputs=selected)
            release.validate_switches(selected, cmd)
            for altered in (cmd + ["--set"], cmd + ["--set=unknown"], cmd + ["--set", "runtime.maxFrameRate=0"],
                            [arg for arg in cmd if arg != "render.bloomScattering=true"]):
                with self.assertRaises(ValueError):
                    release.validate_switches(selected, altered)
            with self.assertRaises(ValueError):
                release.validate_switches({}, cmd)

    def test_private_inputs_are_independent_and_keep_manifest_order(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            source = root / "original"
            source.write_bytes(b"immutable input")
            names = ["project/assets/file-" + str(i) for i in range(12)]
            h = digest(source)
            files = {key: (source, h if i % 2 else None) for i, key in enumerate(names)}
            copied = release.copy_private(files, root)
            self.assertEqual(list(copied), names)
            self.assertEqual(set(copied.values()), {h})
            (root / names[0]).write_bytes(b"edited")
            self.assertEqual(digest(source), h)
            self.assertEqual(digest(root / names[1]), h)
            with self.assertRaises(FileExistsError):
                release.copy_private(files, root)
            self.assertEqual((root / names[0]).read_bytes(), b"edited")

    def test_private_copy_rejects_changes_and_invalid_inputs(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            path = root / "input"
            path.write_bytes(b"data")
            for names in [("project/../escape",), ("bin/a", "bin/A")]:
                with self.assertRaises(ValueError):
                    release.copy_private({k: (path, None) for k in names}, root)
            self.assertFalse((root / "bin").exists())
            with self.assertRaises(ValueError):
                release.copy_private({"bin/player": (path, "0" * 64)}, root)

    def test_route_is_bound_to_the_controller_and_model(self):
        turn = dict(graph=release.TURN_GRAPH, script=release.TURN_SCRIPT)
        self.assertEqual(release.motion_profile(turn),
                         (release.TURN_SCRIPT, release.TURN_MODEL, release.TURN_ROUTE))
        self.assertEqual(release.motion_profile(dict(graph=release.RISE_GRAPH)),
                         (release.FOCUS, release.RISE_MODEL, release.RISE_ROUTE))
        self.assertEqual(release.motion_profile(dict(graph="legacy")), (release.FOCUS, None, release.ROUTE))
        for wrong in [dict(graph=release.TURN_GRAPH), turn | dict(script=release.FOCUS),
                      turn | dict(graph=release.RISE_GRAPH), turn | dict(graph="legacy")]:
            with self.subTest(inputs=wrong), self.assertRaises(ValueError):
                release.motion_profile(wrong)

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
