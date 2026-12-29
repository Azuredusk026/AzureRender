"""Synthetic frame, fallback and pairing boundaries for the Room benchmark."""

from copy import deepcopy
import unittest

from .room_quality_benchmark import (compare, compare_lighting, distribution, lighting_isolation,
                                     host_policy, lighting_record, measure, monitored_process, verify_profile)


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
    def test_pair_resolves_before_computing_the_median(self):
        args = data(4)
        for frame, first, second in zip(args[3], (35, .1, .8, .1), (20, .8, .1, .1), strict=True):
            frame["passes"][-2]["milliseconds"] = first
            frame["passes"][-1]["milliseconds"] = second
        self.assertNotIn("resolvePairMs", measure(*args, 1)["milliseconds"])
        result = measure(*args, 1, pass_groups=True)["milliseconds"]
        self.assertAlmostEqual(result["resolvePairMs"]["median"], .9)
        self.assertAlmostEqual(result["resolvePairMs"]["maximum"], .9)
        self.assertAlmostEqual(result["opaqueMainAndResolvesMs"]["p95"], 7.9)
        single = measure(*data(1), 1, pass_groups=True)["milliseconds"]
        self.assertEqual(single["resolvePairMs"]["p95"], 0.)
        self.assertEqual(single["opaqueMainAndResolvesMs"], single["opaqueAndMainMs"])

    def test_inconsistent_timing_groups(self):
        for fn, sizes in ((compare, (1, 2, 4)), (compare_lighting, (2, 2))):
            batch = [dict(measure(*data(s), 1, pass_groups=bool(i)), timingHash=str(i))
                     for i, s in enumerate(sizes)]
            with self.assertRaisesRegex(ValueError, "Inconsistent timing groups"):
                fn(batch)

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

    def test_lighting_report_matches_the_real_pipeline_and_cache(self):
        for shared in (False, True):
            quality = dict(settings={"render.msaaSharedLighting": {"value": shared}},
                           sharedLighting=dict(requested=shared, available=True, eligible=shared,
                                               reason="" if shared else "disabled"))
            raw = (b"Pipeline cache loaded: bytes=234, state=loaded, profile=1532, indexed=1, multisampled=1, "
                   b"sharedLighting=" + (b"1" if shared else b"0"))
            pipeline = b"\nMSAA shared lighting pipelines ready: samples=4\n"
            log = raw + (pipeline if shared else b"")
            self.assertEqual(lighting_record(quality, log, 4), dict(indexed=True, cacheProfile=1532, shared=shared))
            for bad in (raw if shared else raw + pipeline, log * 2, log.replace(b"loaded,", b"empty,"),
                        log.replace(b"=234", b"=0"), log.replace(b"=1532", b"=0"),
                        log.replace(b"multisampled=1", b"multisampled=0")):
                with self.assertRaises(ValueError):
                    lighting_record(quality, bad, 4)
            for key, value in (("available", False), ("eligible", not shared), ("requested", int(shared)),
                               ("reason", "catalog-limit")):
                other = deepcopy(quality)
                other["sharedLighting"][key] = value
                with self.assertRaises(ValueError):
                    lighting_record(other, log, 4)
            with self.assertRaises(ValueError):
                lighting_record(quality, log, 1)

    def test_lighting_requires_explicit_command_and_fixed_sample_count(self):
        settings = dict(schemaVersion=1, values={"render.qualityTier": 2})
        shadow = dict(activeCascades=4, atlasSize=4096, configuredCascades=4, enabled=True,
                      quality=2, storageSize=4096, tileSize=2048)
        for samples, override in ((2, ["render.msaaSamples=2"]), (4, [])):
            trial = dict(samples=samples, shadow=shadow)
            launch = dict(profile="2-100", overrides=override)
            cmd = ["--capture-fps", "60", "--set", "runtime.maxFrameRate=0",
                   "--set", "render.msaaSharedLighting=true"]
            if override:
                cmd.extend(["--set", *override])
            verify_profile(trial, cmd, launch, settings, shared=True)
            with self.assertRaises(ValueError):
                verify_profile(trial, cmd, launch, settings)
            for bad in (cmd[:4]+cmd[6:], cmd+cmd[4:], cmd+["--set", "render.msaaSamples=2"]):
                with self.assertRaises(ValueError):
                    verify_profile(trial, bad, launch, settings, shared=True)

    def test_process_sampling_and_local_cache(self):
        group = dict(cacheProfile=37)
        slot = {"device-0000000000000025.azpc": ["0" * 64, 100, 938]}
        launch = dict(elapsed=1., sharedCacheUnchanged=True, cacheBefore=slot, cacheAfter=slot)
        watch = dict(pid=4, watch=[[0., [4]], [.5, [4]], [.9, []]])
        snapshots = dict(before={}, after={})
        result = lighting_isolation(group, launch, watch, snapshots)
        self.assertEqual(result, dict(samples=3, observed=2))
        for rows in ([], [[0., []]], [[1., [4, 5]]], [[1., [4.]]], [[1., [5]]], [[False, [4]]],
                     [[.6, [4]], [.6, [4]]], [[1.1, [4]]], [[float("nan"), [4]]], [[.1]]):
            with self.assertRaises(ValueError):
                lighting_isolation(group, launch, dict(pid=4, watch=rows), snapshots)
        for items in (None, {}, {"k.azpc": next(iter(slot.values()))}, dict.fromkeys(slot, ["0" * 64, 0, 938]),
                      dict.fromkeys(slot, ["wrong", 1, 2]), {**slot, "extra-0000000000000025.azpc": [1]}):
            for key in ("cacheBefore", "cacheAfter"):
                with self.assertRaises(ValueError):
                    lighting_isolation(group, dict(launch, **{key: items}), watch, snapshots)
        for changes in ({}, dict(before={}, after={"x": 1})):
            with self.assertRaises(ValueError):
                lighting_isolation(group, launch, watch, changes)

    def test_extended_host_monitor(self):
        for name in ("AzureRender.exe", "AzurePlayer.EXE", "AzureComputeTests.exe",
                     "AzureMaterialViewDeterminismGpuTests.exe", "ctest.exe", "CL.exe",
                     "ninja.exe", "msbuild.exe", "link.exe", "glslc.exe", "dxc.exe"):
            self.assertTrue(monitored_process(name))
        for name in ("nvidia-smi.exe", "python.exe", "AzureRender.log", "myctest.exe"):
            self.assertFalse(monitored_process(name))
        slot = {"device-0000000000000025.azpc": ["0" * 64, 100, 938]}
        launch = dict(elapsed=1., sharedCacheUnchanged=True, cacheBefore=slot, cacheAfter=slot)
        source = dict(pid=4, policy=host_policy(), watch=[[.1, [4]], [.4, [4]], [.7, [4]], [.9, []]])

        def read(evidence):
            return lighting_isolation(dict(cacheProfile=37), launch, evidence, dict(before={}, after={}),
                                      strict_host=True)
        self.assertAlmostEqual(read(source)["maxGapSeconds"], .3)
        for row in (dict(pid=4, watch=source["watch"]), dict(source, policy=None),
                    dict(source, policy=dict(host_policy(), version=True)),
                    dict(source, policy=dict(host_policy(), executables=["ctest.exe"])),
                    dict(source, policy=dict(host_policy(), intervalMs=100.)),
                    dict(source, watch=[[.2, [4]], [.4, []], [.9, [4]]]),
                    dict(source, watch=[[.2, [4]], [.4, [4]]]),
                    dict(source, watch=[[.6, [4]], [.7, [4]]]),
                    dict(source, watch=[[.1, [4]], [.8, [4]]]),
                    dict(source, watch=[[.1, [4]], [.3, [4, 7]], [.6, [4]]])):
            with self.assertRaises(ValueError):
                read(row)

    def test_matched_shared_lighting_and_rejected_drift(self):
        trials = [dict(measure(*data(n), 1), driver="x", identities={"player": "host"}, slot="same",
                       indexed=True, timingHash=str((n, v)), cacheProfile=300+int(v), shared=v)
                  for n in (2, 4) for v in (True, False)]
        result = compare_lighting(trials)
        self.assertEqual(result["samples"]["4"]["multisampleBytes"], 320)
        self.assertEqual(result["samples"]["2"]["relativeGpuReduction"], 0.)
        mixed = deepcopy(trials)
        mixed[0]["processSampling"] = dict(hostPolicy=host_policy())
        with self.assertRaises(ValueError):
            compare_lighting(mixed)
        for broken in (trials[:-1], trials+trials, trials[:1], [dict(t, cacheProfile=23) for t in trials]):
            with self.assertRaises(ValueError):
                compare_lighting(broken)
        for key in ("driver", "identities", "discard", "shadow", "slot", "multisampleBytes", "indexed",
                    "cacheProfile", "shared", "singlePassOpaque"):
            drift = deepcopy(trials)
            drift[0][key] = None
            with self.assertRaises(ValueError):
                compare_lighting(drift)
