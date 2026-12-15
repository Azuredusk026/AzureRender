"""Read-only restart policy tests. Synthetic options model saves without launching the player."""

import json
import unittest
from unittest.mock import patch

from .room_graphics_restart import AA, SAMPLES, STENCIL, QUALITY, ENGINE, label_restart, restart_layer, settings
from .room_graphics_options import LABELS
from .room_graphics_restart import matrix_case, validate_observations


def encode(value):
    return json.dumps(value, separators=(",", ":")).encode()


def slot(quality, percent):
    return encode(dict(schemaVersion=1, payload=[1, quality, percent]))


def authored(values):
    return encode(dict(schemaVersion=1, values=values))


class RestartTests(unittest.TestCase):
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
                               multisampleSourceSlots=slots, multisampleBytes=size, multisampleAllocatedBytes=size,
                               sceneUpscaler="native" if percent == 100 else "fsr1-easu-rcas")
                runtime = dict(renderer="character", activeScripts=8, scriptErrors=[], presentationErrors=[],
                               uiDrawCalls=1, replayedActions=2, replayDelayedFrames=0, mainLightShadow=case["shadow"])
                validate_observations(case, capture, runtime, save, save)
                for change in (dict(sceneUpscaler=None), dict(multisampleFallback="unsupported"),
                               dict(sceneRenderWidth=width + 1), dict(sceneDisplayMaskBytes=0),
                               dict(rasterizationSamples=3), dict(sceneAttachmentFormats=[97, 126, 37])):
                    with self.assertRaises(ValueError):
                        validate_observations(case, capture | change, runtime, save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, runtime | dict(mainLightShadow={}), save, save)
                with self.assertRaises(ValueError):
                    validate_observations(case, capture, runtime, save, dict(save, modifiedNs=43))

    def test_matrix(self):
        for quality in range(3):
            for percent in range(35, 101):
                config, status = settings(authored({"render.exposure": 1}), slot(quality, percent))
                self.assertEqual(status, "saved")
                expected = {"render.exposure": 1, AA: 4 if quality else 1}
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
        base = authored({AA: 0, "render.scalePercent": 100})
        self.assertEqual(settings(base, saved), (json.loads(base), "authored"))
        layer, _ = settings(authored({SAMPLES: 2, STENCIL: False}), saved)
        self.assertEqual(layer["values"], {AA: 4, SAMPLES: 2, STENCIL: False})
        layer, _ = settings(authored({}), saved)
        self.assertEqual(layer["values"], {AA: 4, SAMPLES: 4, STENCIL: True})
        self.assertEqual(saved, slot(2, 50))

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
            self.assertEqual((status, layer["values"][SAMPLES]), ("saved", 2))
            self.assertEqual(files, original)
            with self.assertRaises(ValueError):
                restart_layer(root / "p", root / "other")
            del files[target]
            self.assertEqual(restart_layer(root / "p", root / "save")[1], "absent")

    def test_restart_caption(self):
        initial = "quality={" + ",".join(json.dumps(v, ensure_ascii=False) for v in LABELS["quality"]) + "}"
        caption = label_restart(initial)
        self.assertEqual(len(QUALITY), 7)
        self.assertIn("重启生效", caption)
        self.assertIn("restart", caption)


if __name__ == "__main__":
    unittest.main()
