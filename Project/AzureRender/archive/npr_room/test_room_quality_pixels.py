import unittest
from pathlib import Path
from unittest.mock import patch

import numpy as np

from . import room_quality_pixels as pixels


class PixelReviewTests(unittest.TestCase):
    def test_signed_full_range_and_temporal(self):
        delta = np.array([[[-255, 0, 0], [2, 0, 0]], [[0, 4, 1], [0, -5, 0]]], dtype=np.int16)
        report = pixels.summarize(delta)
        self.assertEqual((report["changed"], report["over4"], report["over16"]), (4, 2, 1))
        self.assertEqual(report["peak"], [0, 0])
        self.assertEqual(report["p999"], 255)
        self.assertAlmostEqual(report["mae"], 267 / 12)
        self.assertEqual(pixels.summarize(-delta - delta)["max"], 510)
        self.assertEqual(pixels.summarize(-delta), report)

    def test_capture_contract(self):
        sample = dict(width=1280, height=720, fps=60, capturedFrames=9, renderedFrames=9, hudEnabled=False,
                      viewFogMatch="matched", qaIsolation="beauty", qaCamera="none", qaLight="current",
                      qaAnimation=False, sceneRenderWidth=858, sceneRenderHeight=482, rasterizationSamples=2,
                      snapshotRasterizationSamples=2, outlineMaskSamples=2, multisampleFallback="",
                      sceneAttachmentFormats=[97, 130, 37], gpu="GPU", qaStateHash="s", cameraProjection=1,
                      cameraNear=.05, cameraFar=1000, shadowDistance=9, antiAliasing=4)
        self.assertEqual(pixels.verify_frame_state(sample, 2, 67)["gpu"], "GPU")
        for key, value in (("fps", 61), ("width", 1920), ("sceneRenderWidth", 857), ("qaCamera", "scene"),
                           ("hudEnabled", True), ("viewFogMatch", "aspect-mismatch"), ("qaAnimation", 0),
                           ("outlineMaskSamples", 1), ("snapshotRasterizationSamples", 4),
                           ("sceneAttachmentFormats", [97, 126, 37]), ("multisampleFallback", "unsupported")):
            with self.subTest(key=key), self.assertRaises(ValueError):
                pixels.verify_frame_state({**sample, key: value}, 2, 67)

    def test_report_requires_actual_path(self):
        for enabled, samples, reason in ((True, 2, ""), (True, 4, ""), (False, 2, "disabled"),
                                         (True, 1, "no-multisampling")):
            state = dict(requested=enabled, eligible=not reason, available=True, reason=reason)
            report = dict(sharedLighting=state, settings={pixels.LIGHTING: dict(value=enabled), "other": "keep"},
                          fallback="", actualSamples=samples, requestedSamples=samples)
            self.assertEqual(pixels.verify_lighting(report, enabled, samples), {"other": "keep"})
            with self.assertRaises(ValueError):
                pixels.verify_lighting(dict(report, actualSamples=3), enabled, samples)
            with self.assertRaises(ValueError):
                pixels.verify_lighting(dict(report, sharedLighting=dict(state, available=False)), enabled, samples)

    def test_temporal_and_exact_checks(self):
        left = dict(images=["zero"] * 9, folder=Path("a"))
        right = dict(images=["zero"] * 8 + ["change"], folder=Path("b"))

        def frame(_path, digest):
            rgba = np.zeros((2, 2, 4), dtype=np.int16)
            if digest == "change":
                rgba[1, 0, 0] = 255
            if digest == "alpha":
                rgba[0, 0, 3] = 1
            return rgba

        with patch.object(pixels, "REGIONS", {"all": (0, 0, 2, 2)}), patch.object(pixels, "frame", frame):
            self.assertEqual(len(pixels.compare_frames(left, left, True)), 9)
            rows = pixels.compare_frames(left, right, False)
            self.assertIsNone(rows[0]["temporalError"])
            self.assertEqual(rows[7]["temporalError"]["changed"], 0)
            self.assertEqual(rows[8]["temporalError"]["peak"], [0, 1])
            with self.assertRaisesRegex(ValueError, "identical"):
                pixels.compare_frames(left, right, True)
            right["images"][-1] = "alpha"
            with self.assertRaisesRegex(ValueError, "Alpha mismatch"):
                pixels.compare_frames(left, right, False)
            right["images"].pop()
            with self.assertRaises(ValueError):
                pixels.compare_frames(left, right, False)

    def test_mixed_inputs(self):
        a, b = Path("tests/a"), Path("tests/b")
        with patch.object(pixels, "trial", side_effect=[dict(inputs=dict(tier=1)), dict(inputs=dict(tier=True))]):
            with self.assertRaisesRegex(ValueError, "Uncontrolled"):
                pixels.audit(a, b)
        with self.assertRaises(ValueError):
            pixels.audit(a, a)
        with self.assertRaises(ValueError):
            pixels.audit(a, Path("other/b"))
