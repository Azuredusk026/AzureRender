"""Verify the launch boundary, active camera, motion and timing gates."""
import copy
import hashlib
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest
from unittest.mock import patch

from .atrium_evaluation_entry import arguments, check_state, digest, environment, project_mounts, valid_key, validate_files
from .atrium_evaluation_release import command_file, gameplay, leaf, measured_environment, percentile
from . import atrium_evaluation_release as release


class EvaluationTests(unittest.TestCase):
    def test_formal_record_recomputes_every_attempt(self):
        path = (Path(__file__).resolve().parents[2] /
                "docs/acceptance/nr/evidence/2026-12-20/q1-atrium-release.json")
        data = json.loads(path.read_bytes())
        fixed = data["fixedView"]
        release.quality_gate({"source": fixed["reference"], "regions": {
            "frame": {"ssim": fixed["ssim"]},
            **{name: {"luma": value} for name, value in fixed["luma"].items()},
        }}, formal=True)
        replay = data["replay"]
        self.assertEqual((replay["frames"], replay["startFrame"], replay["rankOneBased"]), (780, 301, 456))
        self.assertEqual((replay["gpuLimitMs"], replay["cpuWorkLimitMs"]), (13.81, 8))
        self.assertEqual(replay["routeSha256"], release.TURN_ROUTE)
        self.assertEqual([row["ticket"] for row in replay["attempts"]], [11121, 11129, 11135, 11154, 11162])
        accepted = {}
        for row in replay["attempts"]:
            with self.subTest(ticket=row["ticket"]):
                gpu, cpu = percentile(row["gpuMs"]), percentile(row["cpuWorkMs"])
                self.assertEqual((gpu, cpu), (row["gpuP95Ms"], row["cpuWorkP95Ms"]))
                self.assertEqual(row["gpuOver"], sum(ms > 13.81 for ms in row["gpuMs"][300:]))
                self.assertEqual(row["cpuOver"], sum(ms > 8 for ms in row["cpuWorkMs"][300:]))
                self.assertIs(row["passed"], gpu <= 13.81 and cpu <= 8)
                self.assertGreaterEqual(row["acSamples"], 20)
                if row["passed"]:
                    self.assertNotIn(row["stage"], accepted)
                    accepted[row["stage"]] = row["ticket"]
        self.assertEqual(accepted, {"trial": data["delivery"]["selectedTicket"],
                                    "installed": data["delivery"]["installedTicket"]})

    def test_delivery_uses_a_separately_budgeted_sibling(self):
        with TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            run, base, pack, output = (root / "runs" / n for n in ("test", "base", "pack", "output"))
            for parent in (run, base, pack, output, output / "nested"):
                parent.mkdir(parents=True)
            self.assertEqual(release.destination(base, run, pack, None, "copy"), run / "copy")
            with self.assertRaisesRegex(ValueError, "budget"):
                release.destination(base, run, pack, output, "copy")
            for path in (run, base, pack, output, output / "nested"):
                (path / "budget.json").write_text('{"allowed":true}', encoding="utf-8")
            self.assertEqual(release.destination(base, run, pack, output, "copy"), output / "copy")
            for path in (run, base, pack, output / "nested", root, output / ".." / "output"):
                with self.subTest(path=path), self.assertRaises(ValueError):
                    release.destination(base, run, pack, path, "copy")
            with self.assertRaises(ValueError):
                release.destination(base, run, pack, output, "../escape")
            (output / "budget.json").write_text('{"allowed":false}', encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "budget"):
                release.destination(base, run, pack, output, "copy")

    def test_formal_quality_requires_full_image_and_each_region(self):
        score = dict(source=release.FORMAL_REFERENCE,
                     regions={"frame": {"ssim": .95}, "canopy": {"luma": .10},
                              "glass": {"luma": 0}, "reflect": {"luma": -.10}})
        self.assertEqual(release.quality_gate(score, formal=True)["ssim"], .95)
        for name in release.FORMAL_REGIONS:
            for value in (.10001, -.10001, float("nan"), float("inf"), True, ".01"):
                bad = copy.deepcopy(score)
                bad["regions"][name]["luma"] = value
                with self.subTest(name=name, value=value), self.assertRaises(ValueError):
                    release.quality_gate(bad, formal=True)
            bad = copy.deepcopy(score)
            del bad["regions"][name]
            with self.assertRaises(ValueError):
                release.quality_gate(bad, formal=True)
        bad = copy.deepcopy(score)
        bad["regions"]["frame"]["ssim"] = .949999
        with self.assertRaises(ValueError):
            release.quality_gate(bad, formal=True)
        release.quality_gate(bad)
        with self.assertRaises(ValueError):
            release.quality_gate(dict(score, source="other"), formal=True)

    def test_pack_root_must_be_a_direct_managed_sibling(self):
        with TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            run = root / "runs/evaluation"
            sibling = root / "runs/build"
            for parent in (run, sibling, root / "outside", sibling / "nested"):
                (parent / "point").mkdir(parents=True)
            inputs = {"pack": "point"}
            self.assertEqual(release.measured_pack(run, inputs), run / "point")
            self.assertEqual(release.measured_pack(run, inputs, sibling), sibling / "point")
            for bad in (root / "outside", sibling / "nested", sibling / ".." / "build"):
                with self.subTest(path=bad), self.assertRaises(ValueError):
                    release.measured_pack(run, inputs, bad)
            with self.assertRaises(ValueError):
                release.measured_pack(run, {"pack": "../point"}, sibling)

    def fixture_pack(self, pack):
        entries = {}
        for key in ("bin/AzurePlayer.exe", "neutral/shaders/screen.spv", "share/build.json"):
            path = pack / key
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(key.encode())
            entries[key] = digest(path)
        manifest = pack / "manifest.json"
        manifest.write_text(json.dumps(entries), encoding="utf-8")
        return dict(pack=pack.name, build=digest(manifest), exe=entries["bin/AzurePlayer.exe"])

    def test_sibling_pack_checks_manifest_paths_and_executable(self):
        with TemporaryDirectory() as folder:
            pack = Path(folder).resolve() / "point"
            inputs = self.fixture_pack(pack)
            files = release.pack_inventory(pack, inputs)
            self.assertEqual(set(files), {"bin/AzurePlayer.exe", "neutral/shaders/screen.spv", "share/build.json"})
            for key in ("build", "exe"):
                with self.assertRaises(ValueError):
                    release.pack_inventory(pack, dict(inputs, **{key: "0" * 64}))
            (pack / "bin/AzurePlayer.exe").write_bytes(b"tampered player")
            with self.assertRaises(ValueError):
                release.pack_inventory(pack, inputs)
            inputs = self.fixture_pack(pack)
            path = pack / "manifest.json"
            manifest = json.loads(path.read_bytes())
            manifest["bin/../outside"] = "0" * 64
            path.write_text(json.dumps(manifest), encoding="utf-8")
            with self.assertRaises(ValueError):
                release.pack_inventory(pack, dict(inputs, build=digest(path)))
            del manifest["bin/../outside"]
            manifest["bin/azureplayer.exe"] = inputs["exe"]
            path.write_text(json.dumps(manifest), encoding="utf-8")
            with self.assertRaisesRegex(ValueError, "Ambiguous player pack files"):
                release.pack_inventory(pack, dict(inputs, build=digest(path)))

    def test_formal_validation_checks_both_captures_and_timing(self):
        with TemporaryDirectory() as folder:
            runs = Path(folder).resolve() / "runs"
            run, sibling = runs / "evaluation", runs / "build"
            pack = sibling / "point"
            inputs = dict(self.fixture_pack(pack), graph="legacy", lab="lab", ac=True)
            project = run / "lab/project/neutral.azureproject"
            project.parent.mkdir(parents=True)
            project.touch()
            timed, still = "perfFinalCached01", "beautyFinal01"

            def write_json(path, value):
                path.write_text(json.dumps(value), encoding="utf-8")

            log = "Allocator after unload: buffers=0 images=0"
            for index, name in enumerate((timed, still), 1):
                folder = run / name
                folder.mkdir()
                write_json(run / (name+"-inputs.json"), inputs)
                write_json(run / (name+"-dispatch.txt"), dict(id=index, task=name, owner="endfield",
                                                              state="succeeded", run_seconds=80,
                                                              kind="gpu", exit_code=0))
                (run / (name+"-process.log")).write_text("end AC True\n", encoding="utf-8")
                (folder / "log.txt").write_text(log, encoding="utf-8")
                mode = (["--width", "1920", "--height", "1080", "--smoke-frames", "780"] if name == timed else
                        ["--width", "2560", "--height", "1440", "--qa-camera", "scene", "--qa-light", "scene",
                         "--capture-frames", "1"])
                write_json(folder / "cmd.json", [str(pack / "bin/AzurePlayer.exe"), "--resource-root",
                           str(pack / "neutral"), "--project", str(project), "--fixed-frame-step",
                           "--capture-fps", "60", "--headless", *mode, "--disable-parallel-recording",
                           "--set", "runtime.maxFrameRate=60"])
            frames = run / still / "frames"
            frames.mkdir()
            (frames / "frame_000000.png").write_bytes(b"fixture image")
            manifest = dict(width=2560, height=1440, capturedFrames=1, qaCamera="scene", qaLight="scene",
                            qaIsolation="beauty", viewFogMatch="matched")
            write_json(frames / "capture_manifest.json", manifest)
            score = dict(source=release.FORMAL_REFERENCE, trial=inputs, dispatch=2,
                         image=digest(frames / "frame_000000.png"), manifest=digest(frames / "capture_manifest.json"),
                         regions={"frame": {"ssim": .951}, **{name: {"luma": .05} for name in release.FORMAL_REGIONS}})
            result = run / (still+"-result.json")
            write_json(result, score)
            interactions = [dict(frame=i+1, loadError="", scriptErrors=[], presentationErrors=[], camera=[1., 2., 3.],
                                 animations=[dict(node="hero", springBones=dict(joints=[
                                     dict(chain=f"chain-{k}", displacement=0.) for k in range(15)])),
                                     *[dict(node=f"moving-logistics-{n}", time=i/60.) for n in range(10)]])
                            for i in range(780)]
            runtime = dict(routeFrames=interactions, presentationErrors=[], scriptErrors=[], replayedActions=19)
            write_json(run / timed / "runtime.json", runtime)
            timing = dict(width=1920, height=1080, samples=780,
                          cpuFrame=dict(sampleOffsetFrame=0, workSamplesMs=[8.] * 780))
            write_json(run / timed / "timing.json", timing)
            def csv_samples(ms, indices=range(1,781)):
                (run / timed / "timing.csv").write_text(
                    "frame,frameMs\n" + "".join(f"{i},{ms}\n" for i in indices), encoding="utf-8")
            csv_samples(13.81)
            route = hashlib.sha256(json.dumps(interactions, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
            with patch.object(release, "ROUTE", route):
                _, receipt = release.validation(run, timed, still, formal=True, pack_root=sibling)
                self.assertEqual(receipt["mode"], "formal")
                self.assertEqual(receipt["dispatch"], [1, 2])
                self.assertEqual(receipt["packRun"], "build")
                self.assertEqual(receipt["validation"]["gpuP95"], 13.81)
                self.assertEqual(receipt["validation"]["cpuP95"], 8.)
                self.assertEqual(receipt["validation"]["frames"], 780)
                self.assertEqual(len(receipt["validation"]["logisticsTracks"]), 10)
                csv_samples(13.81, reversed(range(1,781)))
                with self.assertRaisesRegex(ValueError, "reordered GPU frames"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                csv_samples(13.81)

                dispatch = run / (still+"-dispatch.txt")
                original_dispatch = json.loads(dispatch.read_bytes())
                write_json(dispatch, dict(original_dispatch, kind="build"))
                with self.assertRaisesRegex(ValueError, "Invalid formal GPU receipt"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                write_json(dispatch, original_dispatch)

                still_command = run / still / "cmd.json"
                command = json.loads(still_command.read_bytes())
                write_json(still_command, [*command, "--resource-root", str(pack / "neutral")])
                with self.assertRaisesRegex(ValueError, "Different replay path"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                write_json(still_command, [*command, "--qa-camera=scene"])
                with self.assertRaisesRegex(ValueError, "Different formal command"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                write_json(still_command, command)

                timing["cpuFrame"]["workSamplesMs"] = [8.0001] * 780
                write_json(run / timed / "timing.json", timing)
                with self.assertRaisesRegex(ValueError, "Frame time outside budget"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                timing["cpuFrame"]["workSamplesMs"] = [8.] * 780
                write_json(run / timed / "timing.json", timing)
                csv_samples(13.8101)
                with self.assertRaisesRegex(ValueError, "Frame time outside budget"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                csv_samples(13.81)
                write_json(run / (still+"-inputs.json"), dict(inputs, capacity=1))
                with self.assertRaisesRegex(ValueError, "Different validation inputs"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                write_json(run / (still+"-inputs.json"), inputs)
                score["regions"]["reflect"]["luma"] = -.1001
                write_json(result, score)
                with self.assertRaisesRegex(ValueError, "Formal brightness budget exceeded"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                release.validation(run, timed, still, pack_root=sibling)
                score["regions"]["reflect"]["luma"] = -.1
                write_json(result, score)
                (run / (still+"-process.log")).unlink()
                with self.assertRaisesRegex(ValueError, "Missing final power state"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                (run / (still+"-process.log")).write_text("end AC True\n", encoding="utf-8")

                for row in interactions:
                    row["animations"][1]["time"] = 0.
                write_json(run / timed / "runtime.json", runtime)
                frozen = hashlib.sha256(json.dumps(interactions, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
                with patch.object(release, "ROUTE", frozen), self.assertRaisesRegex(ValueError, "Stationary logistics"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)
                interactions[1]["animations"].pop()
                write_json(run / timed / "runtime.json", runtime)
                missing = hashlib.sha256(json.dumps(interactions, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
                with patch.object(release, "ROUTE", missing), self.assertRaisesRegex(ValueError, "Incomplete logistics motion"):
                    release.validation(run, timed, still, formal=True, pack_root=sibling)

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
