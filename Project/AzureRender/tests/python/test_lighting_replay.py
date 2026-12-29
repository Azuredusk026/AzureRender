"""A small two-bake gallery exercises the fixed-view replay contract."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import json
import tempfile
import unittest
from pathlib import Path

from PIL import Image

from native_render.lighting_replay import review


class LightingReplayTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name)
        manifest = {"width": 8, "height": 4, "fps": 30, "capturedFrames": 9, "renderedFrames": 9}
        (self.folder / "capture_manifest.json").write_text(json.dumps(manifest), encoding="utf-8")
        self.spec = {"schemaVersion": 1, "frames": 9, "fps": 30, "firstActiveFrame": 2,
                     "transitions": [[1, "warm"], [4, "cool"], [7, "warm"]],
                     "node": "statue", "layers": ["gaze"], "inactiveClips": [8],
                     "regions": {"glass": [0, 0, 3, 4]}, "maxChannelDelta": 1,
                     "minSwitchDelta": 8, "maxMeanStep": 3}
        frames = []
        for i in range(9):
            cool = 3 <= i < 6
            self.picture(i, 100 if cool else 50)
            sample = {"time": i / 30, "weight": 1., "clip": 1}
            actor = {"node": "statue", "samples": [sample], "layers": [
                {"id": "gaze", "samples": [dict(sample, clip=2 if i else 8)], "weight": .5}]}
            frames.append({"frame": i + 1, "levelRevision": 1, "lightingVariant": "cool" if cool else "warm",
                           "levelReference": "gallery", "camera": [0, 0, 1], "target": [0, 0, 0],
                           "viewFovRadians": 1., "animations": [actor], "loading": False, "loadError": "", "scriptErrors": [],
                           "presentationErrors": []})
        self.runtime = {"routeFrames": frames, "scriptErrors": [], "presentationErrors": []}

    def picture(self, index, grey):
        Image.new("RGB", (8, 4), (grey, grey, grey)).save(self.folder / f"frame_{index:06}.png")

    def run_review(self):
        return review(self.runtime, self.folder, self.spec)

    def test_layers_can_start_muted_before_the_active_interval(self):
        first, second = [frame["animations"][0]["layers"][0] for frame in self.runtime["routeFrames"][:2]]
        first["weight"] = 0.
        self.assertTrue(self.run_review()["passed"])
        for invalid in (-.1, float("nan"), False):
            first["weight"] = invalid
            with self.subTest(weight=invalid), self.assertRaises(ValueError):
                self.run_review()
        first["weight"] = second["weight"] = 0.
        with self.assertRaisesRegex(ValueError, "frame 2"):
            self.run_review()

    def test_active_interval_starts_on_a_real_frame(self):
        for start in (0, -1, 10):
            self.spec["firstActiveFrame"] = start
            with self.subTest(start=start), self.assertRaisesRegex(ValueError, "blend interval"):
                self.run_review()

    def test_edge_survey_skips_switches_and_tracks_blend_interval(self):
        self.assertNotIn("edgeSurvey", self.run_review())
        self.spec["edgeSurvey"] = {"radius": 1, "threshold": 32, "maxPixelsPerFrame": 0}
        report = self.run_review()
        self.assertTrue(report["passed"])
        rows = report["edgeSurvey"]
        self.assertEqual([row["frame"] for row in rows["frames"]], [2, 5, 8])
        self.assertEqual(rows["activeTriples"], 2)
        self.assertEqual(rows["candidatePixels"], 0)
        self.assertEqual(rows["peakExcursion"], 0)

    def test_moving_detail_and_single_frame_spike(self):
        for i in range(3):
            image = Image.new("RGB", (8, 4), (50,) * 3)
            image.putpixel((4+i, 3), (230,) * 3)
            image.save(self.folder / f"frame_{i:06}.png")
        self.spec["edgeSurvey"] = {"radius": 1, "threshold": 32}
        self.assertTrue(self.run_review()["passed"])
        self.assertEqual(self.run_review()["edgeSurvey"]["candidatePixels"], 0)
        self.spec["edgeSurvey"]["radius"] = 0
        report = self.run_review()
        self.assertTrue(report["passed"])  # Measurements only, no budget specified.
        self.assertEqual(report["edgeSurvey"]["candidatePixels"], 1)
        self.assertEqual(report["edgeSurvey"]["activeCandidatePixels"], 0)
        self.assertEqual(report["edgeSurvey"]["frames"][0]["firstPeak"], [5, 3])
        self.spec["edgeSurvey"]["maxPixelsPerFrame"] = 0
        self.assertIn([2, "edge candidates", 1], self.run_review()["events"])

    def test_edge_survey_clips_to_the_frame_and_counts_both_signs(self):
        self.spec["edgeSurvey"] = {"radius": 1, "threshold": 32, "maxPixelsPerFrame": 2}
        for i in (3, 4, 5):
            image = Image.new("RGB", (8, 4), (100,) * 3)
            # This static point must not mask a flash on the opposite edge.
            image.putpixel((0, 3), (255,) * 3)
            if i == 4:
                image.putpixel((7, 3), (255,) * 3)
                image.putpixel((5, 1), (0,) * 3)
                image.putpixel((4, 3), (132,) * 3)  # Exactly at threshold.
            image.save(self.folder / f"frame_{i:06}.png")
        report = self.run_review()
        self.assertTrue(report["passed"], report["events"])
        self.assertEqual(report["peakChannelDelta"]["glass"], 0)
        detail = report["edgeSurvey"]
        self.assertEqual(detail["candidatePixels"], 2)
        self.assertEqual(detail["activeCandidatePixels"], 2)
        self.assertEqual(detail["peakExcursion"], 155)
        self.assertEqual(detail["frames"][1]["firstPeak"], [7, 3])
        self.spec["edgeSurvey"]["maxPixelsPerFrame"] = 1
        self.assertIn([5, "edge candidates", 2], self.run_review()["events"])

    def test_edge_survey_rejects_ambiguous_options_and_empty_samples(self):
        valid = {"radius": 1, "threshold": 32}
        for spec in [None, {}, {"radius": 1}, {**valid, "radius": -1}, {**valid, "radius": True},
                     {**valid, "threshold": 255}, {**valid, "threshold": .5}, {**valid, "maxPixels": 0},
                     {**valid, "maxPixelsPerFrame": -1}, {**valid, "maxPixelsPerFrame": False}]:
            self.spec["edgeSurvey"] = spec
            with self.subTest(spec=spec), self.assertRaises(ValueError):
                self.run_review()
        self.spec["edgeSurvey"] = valid
        self.spec["transitions"] = []
        for i, sample in enumerate(self.runtime["routeFrames"]):
            name = "warm" if i % 4 < 2 else "cool"
            sample["lightingVariant"] = name
            self.picture(i, 50 if name == "warm" else 100)
            if not i % 2:
                self.spec["transitions"].append([i+1, name])
        with self.assertRaisesRegex(ValueError, "three-frame"):
            self.run_review()

    def test_skips_only_expected_changes(self):
        data = self.run_review()
        self.assertTrue(data["passed"])
        self.assertEqual(data["samePeriodPairs"], 6)
        self.assertEqual(data["activeFrames"], {"warm": 5, "cool": 3})
        self.assertEqual(data["sampleTimeCounts"], {"base": 8, "gaze": 8})

    def test_one_channel_stalls_at_switch(self):
        frames = self.runtime["routeFrames"]
        frames[3]["animations"][0]["layers"][0]["samples"][0]["time"] = 2 / 30
        self.assertEqual(self.run_review()["longestRepeat"]["gaze"], 1)
        self.spec["maxRepeatedSamples"] = 0
        self.assertIn([4, "repeated samples", "gaze"], self.run_review()["events"])

    def test_single_flash_and_return_drift(self):
        self.picture(4, 125)
        for i in range(6, 9):
            self.picture(i, 52)
        data = self.run_review()
        self.assertFalse(data["passed"])
        self.assertIn([5, "glass", 25], data["events"])
        self.assertIn([7, "glass", 2], data["events"])

    def test_unresponsive_lighting(self):
        for i in range(3, 6):
            self.picture(i, 50)
        self.assertIn([4, "unchanged lighting", 0], self.run_review()["events"])

    def test_rejects_bad_evidence(self):
        self.spec["maxRepeatedSamples"] = 0
        frame = self.runtime["routeFrames"][4]
        gaze = frame["animations"][0]["layers"][0]
        for source, key, invalid in [(self.spec, "maxChannelDelta", float("nan")),
                                     (self.spec, "regions", {"empty": [0, 0, 0, 4]}),
                                     (frame, "frame", 3), (frame, "levelRevision", 2),
                                     (frame, "camera", [0, 0, 1.01]), (frame, "levelReference", "other"),
                                     (self.spec, "maxRepeatedSamples", -1), (self.spec, "maxMeanStep", False),
                                     (frame, "scriptErrors", ["failed"]), (gaze, "weight", 0),
                                     (gaze["samples"][0], "clip", 8), (gaze["samples"][0], "time", float("nan"))]:
            original = source[key]
            source[key] = invalid
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.run_review()
            source[key] = original
        (self.folder / "frame_000002.png").unlink()
        with self.assertRaises(ValueError):
            self.run_review()

    def test_frozen_samples_after_blend(self):
        for frame in self.runtime["routeFrames"][1:]:
            frame["animations"][0]["layers"][0]["samples"][0]["time"] = .4
        with self.assertRaisesRegex(ValueError, "Frozen"):
            self.run_review()

    def test_reference_may_keep_one_bake_and_run_longer(self):
        for frame in self.runtime["routeFrames"]:
            frame["animations"].append(dict(frame["animations"][0], node="fountain"))
        control = copy.deepcopy(self.runtime)
        for frame in control["routeFrames"]:
            frame["lightingVariant"] = "warm"
            frame["animations"].reverse()
        control["routeFrames"].append(dict(control["routeFrames"][-1], frame=10))
        result = review(self.runtime, self.folder, self.spec, control)
        self.assertEqual(result["animationComparison"], {
            "frames": 9, "differentLightingFrames": 3, "differentLightingActiveFrames": 3, "animatorFrames": 18})

    def test_reference_detects_discontinuity_outside_selected_layers(self):
        for frame in self.runtime["routeFrames"]:
            frame["animations"].append(dict(frame["animations"][0], node="fountain"))
        control = copy.deepcopy(self.runtime)
        step = control["routeFrames"][3]
        step["lightingVariant"] = "warm"
        step["animations"][1]["time"] = 0
        with self.assertRaisesRegex(ValueError, "frame 4 on fountain"):
            review(self.runtime, self.folder, self.spec, control)
        del step["animations"][1]["time"]
        step["animations"][0]["layers"][0]["weight"] = .6
        with self.assertRaisesRegex(ValueError, "frame 4 on statue"):
            review(self.runtime, self.folder, self.spec, control)

    def test_rejects_uninformative_or_invalid_reference(self):
        control = copy.deepcopy(self.runtime)
        control["routeFrames"][0]["lightingVariant"] = "cool"
        with self.assertRaisesRegex(ValueError, "different lighting"):
            review(self.runtime, self.folder, self.spec, control)
        step = control["routeFrames"][3]
        step["lightingVariant"] = "warm"
        for key, invalid in [("loading", True), ("frame", 5), ("levelReference", "park"),
                             ("animations", []), ("animations", step["animations"] * 2), ("camera", [9, 9, 9])]:
            saved, step[key] = step[key], invalid
            with self.subTest(key=key), self.assertRaises(ValueError):
                review(self.runtime, self.folder, self.spec, control)
            step[key] = saved
        control["routeFrames"].pop()
        with self.assertRaisesRegex(ValueError, "shorter"):
            review(self.runtime, self.folder, self.spec, control)


if __name__ == "__main__":
    unittest.main()
