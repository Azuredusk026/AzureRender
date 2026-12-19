"""Detached Room contract checks without GPU or writes to project assets."""

from pathlib import Path
import unittest
from unittest.mock import patch

from . import room_graphics_live as live
from .room_graphics_restart import AA, CONTROL_KEYS, SHADOW, control_case, matrix_case
from .room_graphics_live import media_source, preview, quality_evidence, verify_files
from .room_graphics_probe import sha


class RoomContractTests(unittest.TestCase):
    def test_preset_does_not_imply_rendering(self):
        profiles = {name: {"settings": {"MSAA": samples, "MainLightShadowmapResolution": size,
                                       "MainLightShadowsSupported": samples != 1, "ShadowCascadeCount": samples}}
                    for name, samples, size in (("Performant", 1, 256), ("Balanced", 2, 2048), ("HighFidelity", 4, 4096))}
        data = dict(rasterizationSamples=1, antiAliasing=1, antiAliasingPipeline="linear-display-spatial-v1",
                    multisampleRequested=False, multisampleFallback="")
        for i, expected in enumerate((0, 2048, 4096)):
            with self.subTest(i=i):
                status = quality_evidence(profiles, i, data)
                self.assertEqual(status["originalTargetSamples"], 1 << i)
                self.assertEqual(status["originalMainShadow"], expected)
                self.assertEqual(status["actualSamples"], 1)
                self.assertIsNone(status["effectiveMainShadow"])
                self.assertFalse(status["presetForwardedToRenderer"])
                self.assertFalse(status["fsr"])
        for invalid in (-1, 3, True, 1.0):
            with self.assertRaises(ValueError):
                quality_evidence(profiles, invalid, data)
        for change in (dict(multisampleRequested=True), dict(rasterizationSamples=4), dict(multisampleFallback="x"),
                       dict(antiAliasingPipeline="other"), dict(antiAliasing=4)):
            with self.assertRaises(ValueError):
                quality_evidence(profiles, 2, {**data, **change})

    def test_links_require_media_and_approved_digest(self):
        path = Path(__file__).resolve()
        digest = sha(path)
        roots = dict(local=path.parent)
        row = dict(mode="link", root="local", source=path.name, target="room/assets/sample.glb", sha256=digest)
        self.assertEqual(media_source("assets/sample.glb", digest, row, roots), path)
        for change in ({"mode": "copy"}, {"sha256": "0"}):
            self.assertIsNone(media_source("assets/sample.glb", digest, {**row, **change}, roots))
        for rel in ("assets/sample.lua", "assets/sample.glb.azmeta", "profile/file.png", "project.azureproject"):
            self.assertIsNone(media_source(rel, digest, dict(row, target="room/" + rel), roots))
        with self.assertRaises(ValueError):
            verify_files({path: "0"})
        with self.assertRaises(ValueError):
            media_source("assets/sample.glb", digest, dict(row, source="../npr_room/" + path.name), roots)

    def test_interactive_preview_keeps_boot_and_original_inputs(self):
        entry = dict(id="source", materialStencil=True, startupScene="assets:/boot.azurelevel",
                     runtime={"input": {"display-toggle": [290], "room-ui-hide": [292]}})
        settings = dict(antiAliasing=1, renderer="sample")
        nodes = [dict(components={"azure.script": {}}) for _ in range(8)]
        nodes.append(dict(id="room-display-window", components={"azure.window-presentation": {
            "type": "azure.window-presentation", "version": 1, "data": {}}}))
        level = dict(renderSettings=settings, nodes=nodes + [{}] * 607)
        markup = '<head></head><div class="settings-row"><span class="settings-row-label" id="display-vsync-label"></span></div>'
        controller = ("function init()\n    loadFrameRates()\n    self:ui_visible(\"display-panel\", false)\nend\n"
                      "function update()\n    local value = current()\n    if open then editFrameRates() end\nend")
        args = (entry, level, markup, controller, {}, "source")
        with patch("tools.npr_room.room_graphics_sampling.assemble_transition_sampling",
                   return_value=({"id": "transition"}, "published")):
            values = live.interactive_preview(*args, "detached", initial_tier=1)
            for token, tier in (("source", 1), ("", 0), ("detached", False), ("detached", 3)):
                with self.assertRaises(ValueError):
                    live.interactive_preview(*args, token, initial_tier=tier)
        self.assertEqual(entry["id"], "source")
        self.assertEqual(values[live.ENTRY]["id"], "detached")
        self.assertEqual(values[live.ENTRY]["startupScene"], entry["startupScene"])
        inputs = values[live.ENTRY]["runtime"]["input"]
        self.assertEqual({k: v for k, v in inputs.items() if v}, entry["runtime"]["input"])
        self.assertEqual(values[live.LEVEL]["renderSettings"], settings)
        self.assertEqual(values[live.STARTUP], "published")
        self.assertIn("画质（重启生效）", values[live.SCRIPT])
        self.assertIn("optionsLocale = 1, 100, nil", values[live.SCRIPT])
        with self.assertRaisesRegex(ValueError, "Cannot mix"):
            live.materialize(None, {}, None, None, "detached", matrix=True, interactive_tier=1)

    def test_sample_scene_protection(self):
        project = dict(materialStencil=True, startupScene="assets:/boot.azurelevel")
        level = dict(renderSettings=dict(antiAliasing=1, renderer="sample"),
                     nodes=[dict(components={"azure.script": {}})] * 8 + [{}] * 608)
        variants = ((dict(project, materialStencil=False), level), (project, dict(level, nodes=level["nodes"][1:])),
                    (project, dict(level, renderSettings=dict(antiAliasing=4, renderer="sample"))))
        for entry, scene in variants:
            with self.assertRaises(ValueError):
                preview(entry, scene, "", "", "test")

    @patch("tools.npr_room.room_graphics_live.assemble_sampling_preview")
    def test_keyboard_conflict(self, assemble):
        entry = dict(materialStencil=True, startupScene="assets:/boot.azurelevel")
        level = dict(renderSettings=dict(antiAliasing=1, renderer="sample"),
                     nodes=[dict(components={"azure.script": {}})] * 8 + [{}] * 608)
        inputs = {"display-toggle": [], "settings-quality-high": [], "other": [291]}
        assemble.return_value = (dict(entry, runtime=dict(input=inputs)), level, "", "")
        with self.assertRaisesRegex(ValueError, "collision"):
            preview(entry, level, "", "", "test")


class RoomMatrixTests(unittest.TestCase):
    @patch("tools.npr_room.room_graphics_live.measure_legacy")
    @patch("tools.npr_room.room_graphics_live.launch_capture")
    def test_single_run_passes_exit_status(self, launch, inspect):
        launch.return_value = ([], 0)
        live.measure("one", None, None, None, None, None, 0)
        inspect.assert_called_once_with("one", 0)
        self.assertEqual(launch.call_args.args[-1], ["--hud"])
        self.assertEqual([e["key"] for e in launch.call_args.args[-2]], [290, 290, 291, 291])

    def test_second_capture_requires_time_before_creating_a_profile(self):
        with patch.object(live, "matrix_root"), patch.object(live, "case_paths") as paths, \
                patch.object(live, "check_project", return_value=(None, None)), \
                patch.object(live, "matrix_host", return_value=(None, None, None)), \
                patch.object(live, "check_room_size"), patch.object(live.time, "monotonic", return_value=100):
            from unittest.mock import Mock
            folder = Mock()
            paths.return_value = {}, folder
            for deadline in (141, 1500):
                with self.subTest(stop_at=deadline):
                    if deadline == 141:
                        with self.assertRaisesRegex(ValueError, "Insufficient time"):
                            live.capture_case(None, None, None, None, None, None, stop_at=deadline)
                        folder.mkdir.assert_not_called()
                    else:
                        folder.mkdir.side_effect = FileExistsError
                        with self.assertRaises(FileExistsError):
                            live.capture_case(None, None, None, None, None, None, stop_at=deadline)
                        folder.mkdir.assert_called_once_with()

    @patch("tools.npr_room.room_graphics_live.capture_case")
    def test_sync_validation_cli_is_opt_in(self, record):
        args = ["--run", "test", "record", "--case", "q0-s100", "--view", "scene",
                "--host", "handoff.json", "--prepared", "prepared", "--digest", "digest"]
        for flags, expected in (([], False), (["--validate-sync"], True)):
            live.matrix_main(args + flags)
            self.assertIs(record.call_args.kwargs["validate"], expected)

    def test_optional_vulkan_sync_validation(self):
        self.assertEqual(live.validation_environment(False), {})
        flags = live.validation_environment(True)
        self.assertEqual(flags["VK_INSTANCE_LAYERS"], "VK_LAYER_KHRONOS_validation")
        self.assertEqual(flags["VK_LAYER_VALIDATE_SYNC"], "1")
        self.assertEqual(flags["VK_LAYER_SYNCVAL_SUBMIT_TIME_VALIDATION"], "1")
        inserted = b'Inserted device layer "VK_LAYER_KHRONOS_validation"'
        layer = (inserted + b"\nKhronos Validation Layer Active:\n"
                 b"Current Enables: VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT.")
        live.check_sync_log(layer)
        for line in (b"", inserted, layer + b" VUID-03320",
                     layer + b" SYNC-HAZARD", layer + b" UNASSIGNED-Threading"):
            with self.assertRaises(ValueError):
                live.check_sync_log(line)

    def test_views(self):
        self.assertEqual(set(live.VIEWS), {"scene", "panel"})
        for view, key in (("scene", 292), ("panel", 290)):
            events = live.matrix_actions(view)
            self.assertEqual([(e["frame"], e["key"], e["down"]) for e in events],
                             [(1, key, True), (2, key, False)])
        with self.assertRaises(ValueError):
            live.matrix_actions("unknown")

    @patch("tools.npr_room.room_graphics_live.load")
    def test_matrix_rejects_altered_case_and_bad_paths(self, reader):
        case = matrix_case(1, 75)
        reader.return_value = dict(cases=[case])
        for name, view in (("../q1-s75", "scene"), ("q1-s75", "../output"), ("q1-s35", "panel")):
            with self.assertRaises(ValueError):
                live.case_paths(Path("run"), name, view)
        case["config"]["values"]["render.mainLightShadowQuality"] = 2
        with self.assertRaises(ValueError):
            live.case_paths(Path("run"), "q1-s75", "panel")

    def test_one_setting_controls(self):
        for name, percent, key, value in (("msaa-off", 100, AA, 0), ("shadow-off", 100, SHADOW, 0),
                                          ("linear", 50, "render.spatialUpscaling", False)):
            base, test = matrix_case(2, percent), control_case(name)
            self.assertEqual(test["slot"], base["slot"])
            self.assertEqual(test["reference"], base["name"])
            self.assertEqual(test["scene"], base["scene"])
            self.assertEqual(test["config"]["values"], base["config"]["values"] | {key: value})
            self.assertEqual(live.control_settings(test, base["config"]), test["config"])
            self.assertEqual(test["samples"], 1 if name == "msaa-off" else 4)
            self.assertEqual(test["shadow"]["activeCascades"], 0 if name == "shadow-off" else 4)
            self.assertEqual(test["upscaler"], "linear" if name == "linear" else "native")
            self.assertEqual(CONTROL_KEYS[name], key)
            with self.assertRaises(ValueError):
                live.case_paths(Path("run"), name, "panel")
        with self.assertRaises(ValueError):
            control_case("unknown")

    @patch("tools.npr_room.room_graphics_live.verify_view")
    @patch("tools.npr_room.room_graphics_live.load")
    def test_control_provenance(self, read, verify):
        case = control_case("shadow-off")
        data = dict(signature={"pose": "pose", "camera": "camera"}, gpu="gpu",
                    proof=dict(player="player", prepared="prepared", host="host"))
        args = (Path("run"), case, "scene", "token", "prepared", "host")
        read.return_value = verify.return_value = data
        stamp = live.checked_view(*args, None)
        for mismatch in [dict(gpu="device"), dict(signature={"camera": "other"}),
                         *(dict(proof=data["proof"] | {k: "other"}) for k in data["proof"])]:
            read.return_value = verify.return_value = data | mismatch
            with self.assertRaises(ValueError):
                live.checked_view(*args, stamp)
        verify.return_value = data
        with self.assertRaises(ValueError):
            live.checked_view(*args, stamp)
        with self.assertRaises(ValueError):
            live.control_settings(case, matrix_case(1, 100)["config"])

    def test_control_deltas(self):
        import numpy as np
        native = np.zeros((720, 1280, 3), np.uint8)
        variant = native.copy()
        variant[201, 145] = 120
        delta = live.control_metrics("shadow-off", native, variant, native)
        self.assertEqual(delta["regions"]["lamp"]["brighterPixels"], 1)
        self.assertEqual(delta["regions"]["cup"]["changedPixels"], 0)
        self.assertNotIn("againstNative", delta)
        self.assertFalse(live.control_metrics("msaa-off", native, native, native)["signalObserved"])
        linear = live.control_metrics("linear", native, variant, native)["againstNative"]
        self.assertGreater(linear["linear"]["lamp"]["lumaMae"], 0)
        self.assertEqual(linear["fsr"]["lamp"]["lumaMae"], 0)

    def test_references(self):
        for level in range(3):
            for scale in (35, 50, 75, 100):
                self.assertEqual(live.matrix_native(matrix_case(level, scale)), f"q{level}-s100")
        for x, y, right, bottom in live.REGIONS.values():
            self.assertTrue(0 <= x < right <= 1280 and 0 <= y < bottom <= 720)

    def test_timestamp_is_not_a_draw_count(self):
        for level in range(3):
            case = matrix_case(level, 75)
            runtime = dict(mainLightShadow=case["shadow"])
            count = case["samples"]
            capture = dict(snapshotRasterizationSamples=count, outlineMaskSamples=count)
            names = ["character-shadow", "shadow-tile-bounds", "character-main", "fsr1-easu"]
            if level:
                names += ["character-opaque-resolve", "main-multisample-resolve"]
            rows = [dict(name=key, samples=9, averageMs=.15) for key in names]
            timing = dict(gpuPassTimings=rows)
            evidence = live.pass_evidence(case, capture, runtime, timing)
            self.assertEqual(len(evidence["expectedTiles"]), (0, 2, 4)[level])
            self.assertIsNone(evidence["observedViewports"])
            if level:
                side = 512 << level
                self.assertEqual(evidence["expectedTiles"][-1], [side, 0 if level == 1 else side, side, side])
            if level == 1:
                with self.assertRaises(ValueError):
                    live.pass_evidence(case, dict(capture, snapshotRasterizationSamples=4), runtime, timing)
            for broken in (rows[:-1], rows + [rows[0]], rows[:-1] + [dict(rows[-1], samples=False)]):
                with self.assertRaises(ValueError):
                    live.pass_evidence(case, capture, runtime, dict(gpuPassTimings=broken))
            with self.assertRaises(ValueError):
                live.pass_evidence(case, dict(capture, outlineMaskSamples=3), runtime, timing)

    def test_same_frame_guard(self):
        runtime = dict(scene="room", fixedSteps=8, nodes=[{}] * 616, animations=[1], animationFrames=720,
                       levelRevision=1)
        capture = dict(diagnosticView="beauty", fps=60, hudEnabled=False, qaCameraPosition=[1, 2, 3],
                       qaCameraTarget=[0, 0, 0], cameraLens={}, cameraProjection={}, cameraUp=[0, 1, 0],
                       qaExposureEv=0, nprLighting={}, shadowSettings={}, shadowDistance=9,
                       qaLight={}, qaLightScan=False, gradeSettings={}, materialInventory=[])
        ref = live.scene_signature(capture, runtime)
        self.assertNotEqual(ref, live.scene_signature(dict(capture, qaExposureEv=1), runtime))
        self.assertNotEqual(ref, live.scene_signature(capture, dict(runtime, animations=[2])))
        self.assertNotEqual(ref, live.scene_signature(dict(capture, materialInventory=[1]), runtime))
        self.assertEqual(ref, live.scene_signature(capture, dict(runtime, simulationMilliseconds=900)))
        for bad in (dict(capture, hudEnabled=True), dict(capture, diagnosticView="shadow"), dict(capture, fps=30)):
            with self.assertRaises(ValueError):
                live.scene_signature(bad, runtime)
        with self.assertRaises(ValueError):
            live.scene_signature(capture, dict(runtime, fixedSteps=9))

    def test_ui_pair(self):
        import numpy as np
        scene = np.zeros((720, 1280, 3), np.uint8)
        panel = scene.copy()
        panel[48:568, 323:957] = 100
        with self.assertRaises(ValueError):
            live.ui_difference(scene, panel)
        panel[65:175, 1100:1220] = 100
        mask, evidence = live.ui_difference(scene, panel)
        self.assertEqual(evidence["panelFraction"], 1)
        self.assertEqual(evidence["controlFraction"], 0)
        self.assertTrue(mask[75, 1123] and not mask[250, 210])
        panel[172:252, 145:208] = 255
        with self.assertRaises(ValueError):
            live.ui_difference(scene, panel)

    def test_edge_and_detail(self):
        import numpy as np
        a = np.zeros((10, 20, 3), np.uint8)
        self.assertIsNone(live.region_metrics(a, a)["edgeMae"])
        a[:, 10:] = 100
        same = live.region_metrics(a, a)
        self.assertEqual(same["nativeEdgePixels"], 16)
        self.assertEqual((same["edgeMae"], same["detailMae"], same["lumaMae"]), (0, 0, 0))
        softer = live.region_metrics(a, a // 2)
        self.assertGreater(softer["detailMae"], 0)
        self.assertGreater(softer["nativeEdge"], softer["testEdge"])
        self.assertEqual(softer["rgbBias"], [-25] * 3)
        warm = live.region_metrics(a, a + np.array([10, 0, 0], np.uint8))
        self.assertAlmostEqual(warm["lumaMae"], 2.126, places=4)
        with self.assertRaises(ValueError):
            live.region_metrics(a, a[1:])


if __name__ == "__main__":
    unittest.main()
