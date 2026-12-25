"""海天短测的原始帧、通道和预算边界。"""

from hashlib import sha256
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from check_frame_budget import evaluate


class FrameBudgetTests(unittest.TestCase):
    def setUp(self):
        directory = TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.path = Path(directory.name) / "timing.json"
        self.frames = [100.] * 120 + [7.] * 456 + [27.] * 24
        self.meta = {
            "width": 1920, "height": 1080, "sceneWidth": 1920, "sceneHeight": 1080,
            "samples": 600, "gpu": "fixture", "asset": "assets/test_model.gltf",
            "framePacing": {"maximumRate": 0, "presentMode": "OFFSCREEN", "vsync": False},
            "cpuFrame": {"attempts": 600, "completedFrames": 600, "sampleOffsetFrame": 0,
                         "workSamplesMs": [4.] * 600},
            "pipelineInspection": {"failed": 0}, "gpuPassTimings": [],
        }

    def measure(self, passes=None, orbit=None):
        self.path.write_text(json.dumps(self.meta), encoding="utf-8")
        rows = [f"{i},{value}" for i, value in enumerate(self.frames, 1)]
        self.path.with_suffix(".csv").write_text("frame,frameMs\n" + "\n".join(rows), encoding="utf-8")
        if passes is not None:
            self.path.with_suffix(".passes.jsonl").write_text(
                "\n".join(map(json.dumps, passes)), encoding="utf-8")
        if orbit is None:
            return evaluate(self.path, "OceanClouds", profile=passes is not None)
        self.path.with_name("runtime.json").write_text(json.dumps(orbit), encoding="utf-8")
        return evaluate(self.path, "OceanCoast", profile=passes is not None, orbit=True)

    def test_orbit_rejects_stalled_camera_and_scaled_frames(self):
        self.meta["asset"] = "assets/shore.gltf"
        rows = [dict(frame=i, camera=[i, 2, 3], target=[0, 1, 0], viewFovRadians=1.)
                for i in range(1, 601)]
        route = dict(routeFrames=rows, fixedSteps=599, replayedActions=600, replayDelayedFrames=0,
                     sceneUpscaling=dict(path="native", scalePercent=100, enabled=False,
                                         renderWidth=1920, renderHeight=1080))
        self.meta.update(staticOpaqueHits=0, staticShadowHits=1)
        track = [[i, [i, 2, 3], [0, 1, 0], 1.] for i in range(1, 601)]
        expected = sha256(json.dumps(track, separators=(",", ":")).encode()).hexdigest()
        self.assertEqual(self.measure(orbit=route)["track"], expected)
        for item, key, bad in [(rows[120], "camera", rows[119]["camera"]),
                               (rows[122], "camera", rows[120]["camera"]),
                               (rows[201], "viewFovRadians", float("nan")),
                               (rows[-1], "frame", 599), (route, "replayDelayedFrames", 1),
                               (route["sceneUpscaling"], "scalePercent", 80),
                               (self.meta, "staticOpaqueHits", 1)]:
            original = item[key]
            item[key] = bad
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.measure(orbit=route)
            item[key] = original
        rows[-1]["target"] = [0, 2, 0]
        self.assertNotEqual(self.measure(orbit=route)["track"], expected)

    def test_scene_cannot_borrow_another_budget(self):
        self.meta["asset"] = r"D:\isolated\assets\navigation-buoy.gltf"
        self.frames[-25] += .01
        with self.assertRaises(ValueError):
            self.measure()
        buoy = evaluate(self.path, "OceanCloudsMesh", profile=False)
        self.assertFalse(buoy["withinBudget"])
        with self.assertRaises(ValueError):
            evaluate(self.path, "OceanCoast", profile=False)
        for asset in (None, "", "assets/backup-test_model.gltf"):
            self.meta["asset"] = asset
            with self.subTest(asset=asset), self.assertRaises(ValueError):
                self.measure()

    def test_linear_p95_and_exact_threshold(self):
        result = self.measure()
        self.assertAlmostEqual(result["gpuP95Ms"], 8.)
        self.assertTrue(result["withinBudget"])
        self.frames[-25] += .01
        self.assertFalse(self.measure()["withinBudget"])

    def test_observatory_requires_submerged_camera_and_complete_passes(self):
        self.meta["asset"] = "assets/navigation-buoy.gltf"
        self.frames = [9.] * 600
        rows = [dict(frame=i, camera=[i * .01, 2.5 if i < 3 else -7., 3.],
                     target=[0., -8., 0.], viewFovRadians=1., loadError="", loading=False,
                     scriptErrors=[], presentationErrors=[], levelReference="assets:/underwater.azurelevel")
                for i in range(1, 601)]
        runtime = dict(scene="ocean-observatory", activeScripts=2, scriptErrors=[], presentationErrors=[],
                       routeFrames=rows, fixedSteps=599)
        names = ["clouds.ray-march", "ocean.lens-side", "ocean.two-sided-interface", "water.path",
                 "water.caustics", "water.single-scatter", "water.wide-glow", "water.resolve",
                 "water.snow", "object-shadow-atlas"] + [f"p{i}" for i in range(23)]

        def measure():
            self.meta["gpuPassTimings"] = [dict(name=n, samples=600) for n in names]
            self.path.write_text(json.dumps(self.meta), encoding="utf8")
            self.path.with_name("runtime.json").write_text(json.dumps(runtime), encoding="utf8")
            self.path.with_suffix(".csv").write_text("frame,frameMs\n" +
                "".join(f"{i},{v}\n" for i, v in enumerate(self.frames, 1)), encoding="utf8")
            passes = [dict(name=n, milliseconds=.1, available=True) for n in names]
            self.path.with_suffix(".passes.jsonl").write_text(
                "\n".join(json.dumps(dict(frame=i, passes=passes)) for i in range(1, 601)), encoding="utf8")
            return evaluate(self.path, "Observatory", profile=True)

        first = measure()
        self.assertTrue(first["withinBudget"])
        self.assertEqual(len(first["passes"]), 33)
        for obj, key, invalid in [(rows[2], "camera", [0., 1., 0.]), (runtime, "activeScripts", 1),
                                  (runtime, "activeScripts", 0),
                                  (rows[-1], "camera", rows[-2]["camera"]), (names, 3, "ocean.projected-grid")]:
            previous = obj[key]
            obj[key] = invalid
            with self.subTest(key=key), self.assertRaises(ValueError):
                measure()
            obj[key] = previous
        for row in rows[2:]:
            row["camera"] = [1., -8., 6.]
        self.frames = [10.1] * 600
        result = measure()
        self.assertNotEqual(result["track"], first["track"])
        self.assertFalse(result["withinBudget"])

    def test_invalid_input_cannot_be_discarded(self):
        for invalid in (float("nan"), float("inf"), -1, 0):
            with self.subTest(invalid=invalid), self.assertRaises(ValueError):
                self.frames[0] = invalid
                self.measure()
        self.frames.pop(0)
        with self.assertRaises(ValueError):
            self.measure()

    def test_header_and_cpu_samples(self):
        for target, field, value in [(self.meta, "sceneWidth", 1280),
                                     (self.meta["framePacing"], "maximumRate", 60),
                                     (self.meta["cpuFrame"], "sampleOffsetFrame", 1),
                                     (self.meta["cpuFrame"], "workSamplesMs", [1.] * 599),
                                     (self.meta["pipelineInspection"], "failed", 1)]:
            original = target[field]
            target[field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                self.measure()
            target[field] = original
        self.meta["cpuFrame"]["workSamplesMs"] = [8.1] * 600
        with self.assertRaises(ValueError):
            self.measure([])
        self.assertFalse(self.measure()["withinBudget"])

    def test_coast_requires_the_shallow_water_pass(self):
        self.meta["asset"] = "assets/shore.gltf"
        names = ["ocean.projected-grid", "clouds.ray-march", "ocean.shore-transport"] + [
            f"p{i}" for i in range(23)]
        for expected in (True, False):
            if not expected:
                names[2] = "duplicate-work"
            self.meta["gpuPassTimings"] = [dict(name=name, samples=600) for name in names]
            rows = [dict(frame=i, passes=[dict(name=name, milliseconds=1., available=True)
                                         for name in names]) for i in range(1, 601)]
            self.path.write_text(json.dumps(self.meta), encoding="utf-8")
            self.path.with_suffix(".csv").write_text(
                "frame,frameMs\n" + "".join(f"{i},6.0\n" for i in range(1, 601)), encoding="utf-8")
            self.path.with_suffix(".passes.jsonl").write_text(
                "\n".join(map(json.dumps, rows)), encoding="utf-8")
            if expected:
                measured = evaluate(self.path, "OceanCoast", profile=True)
                self.assertIn("ocean.shore-transport", measured["passes"])
            else:
                with self.assertRaises(ValueError):
                    evaluate(self.path, "OceanCoast", profile=True)

    def test_profile_requires_complete_and_aligned_passes(self):
        names = ["ocean.projected-grid", "clouds.ray-march"] + [f"p{i}" for i in range(20)]
        self.meta["gpuPassTimings"] = [dict(name=name, samples=600) for name in names]
        with self.assertRaises(ValueError):
            self.measure()
        rows = [dict(frame=i, passes=[dict(name=name, milliseconds=i / 100, available=True)
                                     for name in names]) for i in range(1, 601)]
        # 首帧初始化不应混入稳态通道。
        rows[0]["passes"].append(dict(name="setup", milliseconds=10., available=True))
        self.meta["gpuPassTimings"].append(dict(name="setup", samples=1))
        result = self.measure(rows)
        self.assertEqual(len(result["passes"]), 22)
        self.assertAlmostEqual(result["passes"]["ocean.projected-grid"]["p95Ms"], 5.7605)
        self.assertEqual(result["tailFrames"], list(range(577, 601)))
        for item, key, bad in [(rows[-1], "frame", 599), (rows[120]["passes"][0], "available", False),
                               (rows[120]["passes"][0], "name", "p0"),
                               (rows[-1]["passes"][1], "milliseconds", float("nan")),
                               (self.meta["gpuPassTimings"][0], "samples", 599)]:
            original = item[key]
            item[key] = bad
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.measure(rows)
            item[key] = original


if __name__ == "__main__":
    unittest.main()
