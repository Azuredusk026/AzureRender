"""Synthetic frame, fallback and pairing boundaries for the Room benchmark."""

from copy import deepcopy
import unittest

from .room_quality_benchmark import compare, distribution, measure, verify_profile


def data(samples):
    def metric(name, ms):
        return dict(name=name, available=True, milliseconds=ms)
    count = 4
    cpu = dict(sampleOffsetFrame=0, completedFrames=count, physicsStepCounts=[0, 1, 1, 1],
               physicsSamplesMs=[.2] * 3, totalSamplesMs=[110, 12, 14, 18],
               workSamplesMs=[100, 10, 11, 16], waitSamplesMs=[10, 2, 3, 2])
    timing = dict(samples=count, cpuFrame=cpu, gpu="device", width=1280, height=720, sceneWidth=1280,
                  sceneHeight=720, viewFogMatch="matched", snapshotRasterizationSamples=samples,
                  snapshotMultisampleAllocatedBytes=samples*32 if samples > 1 else 0,
                  singlePassOpaqueActive=samples == 1, framePacing=dict(
                      maximumRate=0, presentMode="OFFSCREEN", vsync=False, waitFrames=0))
    runtime = dict(renderer="character", scene="room", fixedSteps=count-1, activeScripts=8,
                   replayedActions=2, replayDelayedFrames=0, scriptErrors=[], presentationErrors=[],
                   sceneUpscaling=dict(path="native", scalePercent=100, submittedFrames=count),
                   renderQuality=dict(actualSamples=samples, requestedSamples=samples, fallback="",
                                      antiAliasing=4 if samples > 1 else 0,
                                      mainMultisampleAllocatedBytes=samples*48 if samples > 1 else 0),
                   mainLightShadow=dict(quality=2, atlasSize=4096))
    rows = [dict(frame=str(i), renderPath="traditional", frameMs=value, shadowMs=1, sceneMs=value-2,
                 postProcessMs=1) for i, value in enumerate([100, 11, 12, 18], 1)]
    groups = []
    for i, (depth, main) in enumerate(((50, 40), (6, 1), (1, 6), (3, 4)), 1):
        passes = [metric("character-main", main), metric("character-opaque-depth", depth)]
        if samples > 1:
            passes.extend([metric("character-opaque-resolve", .1), metric("main-multisample-resolve", .2)])
        passes.insert(0, metric("capture", .001024 if i == 2 else 0.))
        groups.append(dict(frame=i, passes=passes))
    return timing, runtime, rows, groups


class BenchmarkTests(unittest.TestCase):
    def test_warmup_quantile_and_sum(self):
        for samples in (1, 2, 4):
            report = measure(*data(samples), 1)
            self.assertEqual(report["overBudget60Hz"], 1)
            self.assertEqual(report["gpuOverBudget60Hz"], 1)
            self.assertEqual(report["milliseconds"]["frameMs"], dict(median=12, p95=18, maximum=18))
            self.assertEqual(report["milliseconds"]["opaqueAndMainMs"]["median"], 7)
        self.assertEqual(distribution(list(range(20)))["p95"], 18)
        for rows in ([], [True], [float("nan")], [float("inf")], [-1]):
            with self.assertRaises(ValueError):
                distribution(rows)

    def test_incomplete_or_conflicting_observations(self):
        for edit in (
            lambda t, r, rows, p: t.update(samples=3),
            lambda t, r, rows, p: t["cpuFrame"].update(sampleOffsetFrame=1),
            lambda t, r, rows, p: t["framePacing"].update(maximumRate=60),
            lambda t, r, rows, p: r["renderQuality"].update(fallback="unsupported"),
            lambda t, r, rows, p: r["renderQuality"].update(requestedSamples=2),
            lambda t, r, rows, p: r.update(activeScripts=7),
            lambda t, r, rows, p: r["sceneUpscaling"].update(path="linear"),
            lambda t, r, rows, p: t.update(viewFogMatch="aspect-mismatch"),
            lambda t, r, rows, p: t.update(snapshotMultisampleAllocatedBytes=0),
            lambda t, r, rows, p: rows[1].update(frame="3"),
            lambda t, r, rows, p: rows[0].update(frameMs=20),
            lambda t, r, rows, p: p[0]["passes"].pop(),
            lambda t, r, rows, p: p[0]["passes"][1].update(available=False),
            lambda t, r, rows, p: p[0]["passes"][0].update(milliseconds=-.00001),
            lambda t, r, rows, p: p[2]["passes"].append(p[2]["passes"][0]),
        ):
            batch = data(4)
            edit(*batch)
            with self.assertRaises(ValueError):
                measure(*batch, 1)
        for discard in (True, -1, 4):
            with self.assertRaises(ValueError):
                measure(*data(1), discard)

    def test_command_and_effective_profile(self):
        settings = dict(schemaVersion=1, values={"render.qualityTier": 2})
        shadow = dict(activeCascades=4, atlasSize=4096, configuredCascades=4, enabled=True,
                      quality=2, storageSize=4096, tileSize=2048)
        for samples, override in ((1, ["render.antiAliasing=0"]), (2, ["render.msaaSamples=2"]), (4, [])):
            trial = dict(samples=samples, shadow=shadow)
            launch = dict(profile="2-100", overrides=override)
            cmd = ["--capture-fps", "60", "--set", "runtime.maxFrameRate=0"]
            if override:
                cmd.extend(["--set", *override])
            verify_profile(trial, cmd, launch, settings)
            for wrong in (cmd[2:], cmd + ["--capture-dir", "x"], cmd + ["--set", "render.qualityTier=1"]):
                with self.assertRaises(ValueError):
                    verify_profile(trial, wrong, launch, settings)
            with self.assertRaises(ValueError):
                verify_profile(trial, cmd, launch, dict(schemaVersion=1, values={"render.qualityTier": 1}))
            with self.assertRaises(ValueError):
                verify_profile(dict(trial, shadow=dict(shadow, atlasSize=2048)), cmd, launch, settings)

    def test_unbalanced_runs_and_shadow_drift(self):
        trials = [dict(measure(*data(n), 1), driver="x", identities={"player": "host"}, slot="same", timingHash=str(n))
                  for n in (1, 2, 4)]
        aggregate = compare(trials)["samples"]["4"]
        self.assertEqual(aggregate["multisampleBytes"], 320)
        self.assertEqual((aggregate["measured"], aggregate["overBudget60Hz"], aggregate["gpuOverBudget60Hz"]),
                         (3, 1, 1))
        for bad in (trials + trials, trials[:-1], trials + [dict(trials[1], timingHash="x")]):
            with self.assertRaises(ValueError):
                compare(bad)
        for key in ("shadow", "identities", "slot", "gpu", "driver", "discard"):
            drift = deepcopy(trials)
            drift[0][key] = None
            with self.assertRaises(ValueError):
                compare(drift)
