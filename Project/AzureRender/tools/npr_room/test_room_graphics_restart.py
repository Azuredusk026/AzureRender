"""Read-only restart policy tests. Synthetic options model saves without launching the player."""

import json
import unittest
from unittest.mock import patch

from .room_graphics_options import LABELS
from .room_graphics_restart import (
    AA, CONTROL_KEYS, ENGINE, QUALITY, SAMPLES, SCALE, SHADOW, STENCIL, control_case, label_restart, matrix_case,
    factory_restart_layer, factory_settings, restart_layer, slider_position,
    settings, strict_json, validate_observations, validate_upscaling,
)


def encode(value):
    return json.dumps(value, separators=(",", ":")).encode()


def slot(quality, percent):
    return encode(dict(schemaVersion=1, payload=[1, quality, percent]))


def authored(values):
    return encode(dict(schemaVersion=1, values=values))


class RestartTests(unittest.TestCase):
    def test_room_slider_background(self):
        import numpy as np
        rgb = np.zeros((720, 1280, 3), np.uint8)
        self.assertIsNone(slider_position(rgb, 50, False))
        rgb[284, [633, 634, 642, 643]] = (106, 188, 193)
        self.assertIsNone(slider_position(rgb, 50, False))
        with self.assertRaises(ValueError):
            slider_position(rgb, 50, True)

    def test_fading_track_requires_the_correct_background(self):
        import numpy as np
        scene = np.full((720, 1280, 3), 180, np.uint8)
        rgb = scene.copy()
        rgb[276:293, 586:802] = np.rint((np.array([68., 65., 97.]) ** 2.2 + .137 * 180 ** 2.2) ** (1 / 2.2))
        rgb[276:293, 708:725] = (105, 171, 178)
        self.assertEqual(slider_position(rgb, 75, True, fade_background=scene), 716)
        with self.assertRaises(ValueError):
            slider_position(rgb, 75, True, fade_background=np.zeros_like(rgb))
        for wrong in ((180, 180, 180), (99, 76, 119)):
            damaged = rgb.copy()
            damaged[276:293, 600:612] = wrong
            with self.assertRaises(ValueError):
                slider_position(damaged, 75, True, fade_background=scene)

    def test_room_slider_and_track(self):
        import numpy as np
        rgb = np.zeros((720, 1280, 3), np.uint8)
        for percent, cx in ((35, 595), (50, 640), (75, 717), (100, 793)):
            rgb[276:293, 586:802] = (76, 72, 108)
            rgb[276:293, cx - 8:cx + 9] = (106, 188, 193)
            self.assertEqual(slider_position(rgb, percent, True), cx)
            with self.assertRaises(ValueError):
                slider_position(rgb, percent, False)
        for box, color in (((276, 293, 586, 785), (0, 0, 0)),
                           ((276, 277, 785, 802), (76, 72, 108)),
                           ((276, 293, 793, 794), (76, 72, 108)),
                           ((276, 293, 785, 802), (0, 255, 32)),
                           ((276, 293, 785, 802), (76, 72, 108))):
            damaged = rgb.copy()
            y, v, x, u = box
            damaged[y:v, x:u] = color
            for visible in (True, False):
                with self.assertRaises(ValueError):
                    slider_position(damaged, 100, visible)
        with self.assertRaises(ValueError):
            slider_position(rgb, 75, True)

    def test_conflicting_report_json(self):
        for text in (b'{"sceneUpscaling":{},"sceneUpscaling":{}}',
                     b'{"sceneUpscaling":{"path":"native","path":"incomplete"}}',
                     b'{"sceneUpscaling":{"sharpnessStops":NaN}}'):
            with self.assertRaises(ValueError):
                strict_json(text)

    def test_explicit_filter_flag(self):
        for value in [False, True]:
            key = CONTROL_KEYS["linear"]
            layer, _ = settings(authored({key: value}), slot(2, 50))
            self.assertIs(layer["values"][key], value)
        for value in [0, 1, None, "false", {}]:
            with self.assertRaises(ValueError):
                settings(authored({key: value}), slot(2, 50))

    def test_explicit_linear_only(self):
        trace = dict(path="linear", enabled=False, spatialEnabled=True, scalePercent=50, easuExecuted=False,
                     rcasExecuted=False, renderWidth=640, renderHeight=360, inputWidth=640, inputHeight=360,
                     outputWidth=1280, outputHeight=720, sharpnessStops=None, fallbackReason="no-upscaler",
                     submission=9, submittedFrames=9, easuFrames=0, rcasFrames=0)
        control = control_case("linear")
        self.assertEqual(validate_upscaling(control, trace, 9), 0)
        for change in (dict(path="native"), dict(fallbackReason=None), dict(enabled=True),
                       dict(easuFrames=1, rcasFrames=1), dict(spatialEnabled=False)):
            with self.assertRaises(ValueError):
                validate_upscaling(control, trace | change, 9)
        for quality in range(3):
            main = matrix_case(quality, 50)
            for candidate in (main, main | dict(upscaler="linear")):
                with self.assertRaises(ValueError):
                    validate_upscaling(candidate, trace, 9)
        control["config"]["values"][CONTROL_KEYS["linear"]] = 0
        with self.assertRaises(ValueError):
            validate_upscaling(control, trace, 9)

    def test_native_after_previous_upscale(self):
        before = dict(submission=8, submittedFrames=8, easuFrames=4, rcasFrames=4)
        native = dict(path="native", enabled=False, spatialEnabled=True, scalePercent=100, easuExecuted=False,
                      rcasExecuted=False, renderWidth=1280, renderHeight=720, inputWidth=1280, inputHeight=720,
                      outputWidth=1280, outputHeight=720, sharpnessStops=None, fallbackReason="native-resolution",
                      submission=9, submittedFrames=9, easuFrames=4, rcasFrames=4)
        case = matrix_case(2, 100)
        self.assertEqual(validate_upscaling(case, native, 1, before), 0)
        with self.assertRaises(ValueError):
            validate_upscaling(case, native, 9)
        with self.assertRaises(ValueError):
            validate_upscaling(case, native | dict(easuFrames=5, rcasFrames=5), 1, before)

    def test_matrix_checker_with_simulated_reports(self):
        for quality in range(3):
            for percent in (35, 50, 75, 100):
                case = matrix_case(quality, percent)
                samples = 1 << quality
                width, height = 1280 * percent // 100, 720 * percent // 100
                pixels = width * height
                slots = 2 if quality else 0
                size = pixels * slots * samples * 21
                save = dict(data=json.loads(slot(quality, percent)), modifiedNs=42)
                capture = dict(width=1280, height=720, sceneRenderWidth=width, sceneRenderHeight=height,
                               renderedFrames=9, capturedFrames=9, sceneDisplayMaskFormat="R8_UNORM",
                               sceneDisplayMaskImages=2, sceneDisplayMaskBytes=2 * pixels, antiAliasing=4 if quality else 1,
                               multisampleRequested=bool(quality), requestedRasterizationSamples=samples,
                               rasterizationSamples=samples, multisampleFallback="", sceneAttachmentFormats=[97, 130, 37],
                               multisampleSourceSlots=slots, multisampleBytes=size, multisampleAllocatedBytes=size)
                active = percent < 100
                trace = dict(path="fsr1-easu-rcas" if active else "native", enabled=active, spatialEnabled=True,
                             scalePercent=percent, easuExecuted=active, rcasExecuted=active, renderWidth=width,
                             renderHeight=height, inputWidth=width, inputHeight=height, outputWidth=1280,
                             outputHeight=720, sharpnessStops=.20000000298023224 if active else None,
                             fallbackReason=None if active else "native-resolution", submission=9,
                             submittedFrames=9, easuFrames=7 if active else 0, rcasFrames=7 if active else 0)
                runtime = dict(renderer="character", activeScripts=8, scriptErrors=[], presentationErrors=[],
                               uiDrawCalls=1, replayedActions=2, replayDelayedFrames=0, mainLightShadow=case["shadow"],
                               sceneUpscaling=trace)
                validate_observations(case, capture, runtime, save, save)
                hidden = runtime | dict(uiDrawCalls=0)
                validate_observations(case, capture, hidden, save, save, panel=False)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, hidden, save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, hidden | dict(replayedActions=0), save, save, panel=False)
                for change in (dict(multisampleFallback="unsupported"), dict(multisampleFallback=None),
                               dict(sceneUpscaler="incomplete"), dict(sceneUpscaling=trace | dict(enabled=not active)),
                               dict(rasterizationSamples=True), dict(width=1280.0),
                               dict(sceneRenderWidth=width + 1), dict(sceneDisplayMaskBytes=0),
                               dict(rasterizationSamples=3), dict(sceneAttachmentFormats=[97, 126, 37])):
                    with self.assertRaises(ValueError):
                        validate_observations(case, capture | change, runtime, save, save)
                for change in (dict(inputWidth=width+1), dict(renderHeight=height-1), dict(outputHeight=1080),
                               dict(scalePercent=0), dict(sharpnessStops=.4), dict(path="held-frame"),
                               dict(submission=True), dict(rcasFrames=-1), dict(easuFrames=False),
                               dict(scalePercent=float(percent)), dict(sharpnessStops=float("nan")),
                               dict(sharpnessStops=float("inf")), dict(enabled=int(active)), dict(spatialEnabled=False),
                               dict(enabled=not active), dict(rcasExecuted=not active), dict(easuFrames=8),
                               dict(easuFrames=10, rcasFrames=10), dict(submittedFrames=0), dict(submission=0),
                               dict(fallbackReason="diagnostic-view")):
                    with self.assertRaises(ValueError):
                        validate_observations(case, capture, runtime | dict(sceneUpscaling=trace | change), save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, runtime | dict(sceneUpscaling=None), save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture | dict(sceneUpscaling=trace),
                                          runtime | dict(sceneUpscaling=trace | dict(path="none")), save, save)
                with self.assertRaises(ValueError):
                    shadow = case["shadow"] | dict(enabled=int(bool(quality)))
                    validate_observations(case, capture, runtime | dict(mainLightShadow=shadow), save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, runtime | dict(mainLightShadow={}), save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, runtime, save, dict(save, modifiedNs=43))

    def test_matrix(self):
        for quality in range(3):
            for percent in range(35, 101):
                config, status = settings(authored({"render.exposure": 1}), slot(quality, percent))
                self.assertEqual(status, "saved")
                expected = {"render.exposure": 1, AA: 4 if quality else 1, SHADOW: quality}
                if quality:
                    expected.update({SAMPLES: (1 << quality), STENCIL: True})
                self.assertEqual(config, dict(schemaVersion=1, values=expected))

    def test_invalid_slots(self):
        base = authored({"render.scalePercent": 65})
        self.assertEqual(settings(base, None), (json.loads(base), "absent"))
        for raw in (b"{}", b"{", b"null", b"\xff", slot(False, 50), slot(0, 34), slot(0, 101), slot(3, 50),
                    slot(-1, 50), slot(1.5, 50), slot(2, "50"), slot(2, 50.0), slot(0, float("nan")),
                    b'{"schemaVersion":1,"schemaVersion":1,"payload":[1,1,50]}',
                    b'{"schemaVersion":2,"payload":[1,1,50]}', b'{"schemaVersion":true,"payload":[1,1,50]}',
                    b'{"schemaVersion":1,"payload":[2,1,50]}', b'{"schemaVersion":1,"payload":[1,1,50,0]}'):
            self.assertEqual(settings(base, raw), (json.loads(base), "invalid"))

    def test_overrides_and_restore(self):
        saved = slot(2, 50)
        base = authored({AA: 0, SCALE: 100, SHADOW: 1})
        self.assertEqual(settings(base, saved), (json.loads(base), "authored"))
        for overrides, additions in (
            ({AA: 0, SCALE: 100}, {SHADOW: 2}),
            ({AA: 4}, {SAMPLES: 4, STENCIL: True, SHADOW: 2}),
            ({SHADOW: 0}, {AA: 4, SAMPLES: 4, STENCIL: True}),
            ({SAMPLES: 2, STENCIL: False}, {AA: 4, SHADOW: 2}),
            ({SCALE: 35, SAMPLES: 2}, {AA: 4, STENCIL: True, SHADOW: 2}),
            ({}, {AA: 4, SAMPLES: 4, STENCIL: True, SHADOW: 2}),
        ):
            layer, status = settings(authored(overrides), saved)
            self.assertEqual(status, "saved")
            self.assertEqual(layer["values"], overrides | additions)
        for mode in range(5):
            layer, _ = settings(authored({AA: mode}), slot(0, 75))
            self.assertEqual(layer["values"], {AA: mode, SHADOW: 0})
        self.assertEqual(saved, slot(2, 50))

    def test_matrix_uses_restart_layer(self):
        for quality in range(3):
            for percent in (35, 50, 75, 100):
                layer, _ = settings(authored({}), slot(quality, percent))
                self.assertEqual(matrix_case(quality, percent)["config"], layer)
                self.assertNotIn(SCALE, layer["values"])

    def test_invalid_authored_fields(self):
        for key, bad in ((AA, (-1, 5)), (SAMPLES, (1, 3, 5)), (STENCIL, (0, 1, "true")),
                         (SHADOW, (-1, 3)), (SCALE, (34, 101, 50.0))):
            for value in (*bad, None, "1", 1.0, [], {}):
                with self.subTest(key=key, value=value), self.assertRaisesRegex(ValueError, key):
                    settings(authored({key: value}), slot(2, 50))
            if key != STENCIL:
                with self.assertRaisesRegex(ValueError, key):
                    settings(authored({key: True}), None)
        with self.assertRaises(ValueError):
            settings(b'{"schemaVersion":1,"values":{"render.exposure":1e999}}', slot(0, 100))

    def test_authored_errors(self):
        for raw in (b"{}", authored({"private": 1}), authored(None)):
            with self.assertRaises(ValueError):
                settings(raw, slot(2, 50))

    def test_committed_file_only(self):
        root = ENGINE / "build/runs/test-room-c48-fixture/room"
        token = "c48-" + "d" * 32
        committed = slot(1, 75)
        pending = slot(2, 100)
        target = root / "save" / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
        files = {target: committed, target.with_suffix(".pending"): pending,
                 root / "p/project.azureproject": encode(dict(id=token, schemaVersion=1))}
        original = files.copy()
        with patch("tools.npr_room.room_graphics_restart.guarded_read",
                   side_effect=lambda path, limit, **kw: files.get(path, kw.get("missing"))):
            layer, status = restart_layer(root / "p", root / "save")
            self.assertEqual((status, layer["values"][SAMPLES], layer["values"][SHADOW]), ("saved", 2, 1))
            self.assertEqual(files, original)
            with self.assertRaises(ValueError):
                restart_layer(root / "p", root / "other")
            files[target] = slot(1, 34)
            self.assertEqual(restart_layer(root / "p", root / "save"), (json.loads(authored({})), "invalid"))
            del files[target]
            self.assertEqual(restart_layer(root / "p", root / "save")[1], "absent")
            for bad in (None, False, token.upper(), "../save", ""):
                files[root / "p/project.azureproject"] = encode(dict(id=bad, schemaVersion=1))
                with self.assertRaises(ValueError):
                    restart_layer(root / "p", root / "save")

    def test_factory_defaults_and_compatibility(self):
        base = authored({"render.exposure": 1})
        high = {"render.exposure": 1, AA: 4, SAMPLES: 4, STENCIL: True, SHADOW: 2}
        bad = (b"", b"{", b"null", b"\\xff", slot(False, 100), slot(3, 50), slot(1, 34), slot(0, 101),
               encode(dict(schemaVersion=2, payload=[1, 0, 70])), encode(dict(schemaVersion=1, payload=[2, 1, 80])),
               b'{"schemaVersion":1,"payload":[1,0,75],"payload":[1,1,75]}')
        for raw in (None, *bad):
            state = "absent" if raw is None else "invalid"
            self.assertEqual(settings(base, raw), (json.loads(base), state))
            config, reason = factory_settings(base, raw)
            self.assertEqual(reason, "factory-" + state)
            self.assertEqual(config["values"], high)
            self.assertNotIn(SCALE, config["values"])
        self.assertEqual(factory_settings(base, None)[0], factory_settings(base, slot(2, 100))[0])

    def test_factory_preserves_saved_matrix(self):
        for quality in range(3):
            for percent in range(35, 101):
                raw = slot(quality, percent)
                self.assertEqual(factory_settings(authored({}), raw), settings(authored({}), raw))
                self.assertNotIn(SCALE, factory_settings(authored({}), raw)[0]["values"])

    def test_factory_override_and_restoration(self):
        forced = {AA: 1, SHADOW: 0, SCALE: 42, STENCIL: False, SAMPLES: 2}
        for raw in (None, b"{", slot(1, 75), slot(2, 100)):
            self.assertEqual(factory_settings(authored(forced), raw)[0]["values"], forced)
            partial = factory_settings(authored({SHADOW: 0, SCALE: 50}), raw)[0]["values"]
            self.assertEqual((partial[SHADOW], partial[SCALE]), (0, 50))
            restored = factory_settings(authored({}), raw)[0]["values"]
            self.assertEqual((restored[SHADOW], restored[SAMPLES]), (1, 2) if raw == slot(1, 75) else (2, 4))
            self.assertNotIn(SCALE, restored)
            with self.assertRaisesRegex(ValueError, SAMPLES):
                factory_settings(authored({SAMPLES: 3}), raw)

    def test_factory_rejected_write_and_scope(self):
        root = ENGINE / "build/runs/test-room-c416-factory/room"
        token = "c416-" + "a" * 32
        target = root / "save" / ("project-" + token.encode().hex()) / "save-room-graphics-options.json"
        files = {root / "p/project.azureproject": encode(dict(schemaVersion=1, id=token)),
                 target.with_suffix(".pending"): slot(0, 35)}
        with patch.object(type(root), "resolve", lambda path, **kw: path), patch(
                "tools.npr_room.room_graphics_restart.guarded_read",
                side_effect=lambda path, limit, **kw: files.get(path, kw.get("missing"))):
            for raw in (None, slot(1, 75), b"{"):
                if raw is not None:
                    files[target] = raw
                before = files.copy()
                actual = factory_restart_layer(root / "p", root / "save")
                self.assertEqual(actual, factory_settings(authored({}), raw))
                self.assertEqual(files, before)
            with self.assertRaises(ValueError):
                factory_restart_layer(root / "p", root / "other")
            files[root / "p/project.azureproject"] = encode(dict(schemaVersion=1, id="production"))
            with self.assertRaises(ValueError):
                factory_restart_layer(root / "p", root / "save")

    def test_restart_caption(self):
        initial = "quality={" + ",".join(json.dumps(v, ensure_ascii=False) for v in LABELS["quality"]) + "}"
        caption = label_restart(initial)
        self.assertEqual(len(QUALITY), 7)
        self.assertIn("重启生效", caption)
        self.assertIn("restart", caption)


if __name__ == "__main__":
    unittest.main()
