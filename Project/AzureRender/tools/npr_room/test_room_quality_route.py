"""Guard the installed Room graphics route against silent fallback and stale slot evidence."""

import json
from copy import deepcopy
import unittest
from unittest.mock import patch

from .room_quality_route import LEVELS, RESOLVES, allocations, compare, desktop_input, graphics_slot, route_passes


def inputs(tier):
    count = 1 << tier
    mode = 4 if tier else 1
    size = 512 if tier else 0
    quality = dict(tier=tier, source="project", requestedSamples=count, actualSamples=count,
                   antiAliasing=mode, fallback="", mainMultisampleAllocatedBytes=size)
    capture = dict(rasterizationSamples=count, requestedRasterizationSamples=count,
                   snapshotRasterizationSamples=count, outlineMaskSamples=count, antiAliasing=mode,
                   multisampleRequested=bool(tier), multisampleFallback="", multisampleBytes=size)
    timing = dict(snapshotRasterizationSamples=count, snapshotMultisampleAllocatedBytes=size)
    return quality, capture, timing


def route(first, tier, *, desktop=False):
    initial, scaled = (38, 18) if desktop else (33, 7)
    visits = LEVELS[:-1] + [LEVELS[-1]] * (initial if first else 21)
    frames, timing = [], []
    for i, level in enumerate(visits, 1):
        frames.append(dict(frame=i, levelReference=level, scriptErrors=[], presentationErrors=[], loadError=""))
        names = ["character-main", "character-opaque-depth", "post-process-hud", "capture"]
        if tier:
            names.extend(sorted(RESOLVES))
        if not first or i > len(visits) - scaled:
            names.append("fsr1-easu")
        timing.append(dict(frame=i, passes=[dict(name=n, available=True) for n in names]))
    return frames, timing


class RoomQualityRoute(unittest.TestCase):
    def test_allocations_and_fallback(self):
        for tier in range(3):
            self.assertEqual(allocations(tier, *inputs(tier))["samples"], 1 << tier)
        for index, field, value in ((0, "actualSamples", True), (0, "mainMultisampleAllocatedBytes", 4),
                                    (1, "multisampleFallback", "unsupported"), (1, "outlineMaskSamples", 4),
                                    (2, "snapshotMultisampleAllocatedBytes", 1), (2, "snapshotRasterizationSamples", 2)):
            values = inputs(0)
            values[index][field] = value
            with self.subTest(field=field), self.assertRaises(ValueError):
                allocations(0, *values)

    def test_route_rejects_late_scale_missing_resolves_and_bad_entrance(self):
        self.assertEqual(route_passes(*route(True, 1), True, 1)[1], 7)
        for tier in (0, 2):
            frames, timing = route(False, tier)
            self.assertEqual(route_passes(frames, timing, False, tier)[1], 21)
            damaged = deepcopy(timing)
            damaged[4]["passes"].pop()
            with self.assertRaises(ValueError):
                route_passes(frames, damaged, False, tier)
            row = timing[-1]["passes"]
            if tier:
                row.pop(-2)
            else:
                row.append(dict(name="character-opaque-resolve", available=True))
            with self.assertRaises(ValueError):
                route_passes(frames, timing, False, tier)
        frames, timing = route(False, 0)
        frames[2]["levelReference"] = LEVELS[0]
        with self.assertRaises(ValueError):
            route_passes(frames, timing, False, 0)

    def test_desktop_routes_have_separate_release_and_dropdown_frames(self):
        for first, tier in ((True, 1), (False, 0), (False, 2)):
            frames, timing = route(first, tier, desktop=True)
            visits, scaled = route_passes(frames, timing, first, tier, desktop=True)
            self.assertEqual((visits[-1][1], scaled), (38, 18) if first else (21, 21))
            if first:
                with self.assertRaises(ValueError):
                    route_passes(frames, timing, first, tier)
                frames_old, timing_old = route(first, tier)
                with self.assertRaises(ValueError):
                    route_passes(frames_old, timing_old, first, tier, desktop=True)
            timing[-scaled]["passes"].pop()
            with self.assertRaises(ValueError):
                route_passes(frames, timing, first, tier, desktop=True)

    def test_desktop_release_reaches_the_scene_before_tier_selection(self):
        targets = ["display-toggle", "settings-scale-percent", "settings-quality-choice", "settings-quality-low"]
        samples = [dict(sceneExtent=extent, outputExtent=[1280, 720])
                   for extent in ([1280, 720], [858, 482], [858, 482])]
        schedule = [150, 100, "scene.nodeCount", 3, "game.state", "render.sampling", "setting.render.msaaSamples",
                    "setting.render.mainLightShadowQuality", targets[0], 6, "engine.frameCount", targets[1], 3,
                    "render.sampling", targets[2], 3, targets[3], 4, "render.sampling", "game.state"]
        steps = []
        for name in schedule:
            if isinstance(name, int):
                steps.append(dict(op="wait-frames", frames=name))
            elif name in targets:
                steps.append(dict(op="input", event=dict(action="click", target=name)))
            else:
                steps.append(dict(op="query", name=name))
        steps[2].update(op="wait-until", equals=620)
        results = [None] * len(steps)
        results[6], results[7], results[10] = 2, 1, 24
        results[5], results[13], results[18] = map(json.dumps, samples)
        validation = dict(steps=[dict(step=i, passed=True, value=value) for i, value in enumerate(results)])
        kernel = dict(requested=0, mode="contact-hardening", fixedComparisonsPerCascade=None)
        proof = dict(actions=targets, sampling=samples, nodes=620, scripts=8, coverage=1, center=622,
                     filter=kernel, sync=True)
        capture = dict(mainLightShadowFilter=kernel)
        runtime = dict(routeFrames=[{}] * 44, mainLightShadowFilter=kernel)
        desktop_input(proof, steps, validation, True, 0, capture, runtime)
        for owner, key, value in ((validation["steps"][13], "value", results[5]),
                                  (validation["steps"][10], "value", 25),
                                  (validation["steps"][6], "step", 4),
                                  (validation["steps"][6], "value", 4), (validation["steps"][7], "value", 2),
                                  (proof, "coverage", .95), (proof, "center", 600), (proof, "sync", False),
                                  (proof, "scripts", 7), (proof, "nodes", 616), (steps[15], "frames", 1),
                                  (steps[8]["event"], "target", "other"), (steps[13], "name", "game.state"), (capture, "mainLightShadowFilter", {})):
            with self.subTest(key=key, value=value):
                old = owner[key]
                owner[key] = value
                with self.assertRaises(ValueError):
                    desktop_input(proof, steps, validation, True, 0, capture, runtime)
                owner[key] = old

    def test_unchanged_bytes_with_new_timestamp_are_rejected(self):
        key = "project-01/save-room-graphics-options.json"
        after = {key: ["d", 38, 70]}
        proof = dict(first=False, before=deepcopy(after), after=after, payload=[1, 0, 69])
        observation = dict(record=["d", 70, dict(schemaVersion=1, payload=[1, 0, 69])])
        saved = dict(exitCode=0, cacheAfter={"cache": 4}, after=after, observed=[observation])
        self.assertEqual(graphics_slot(saved, proof), (key, after[key]))
        proof["before"][key][2] = 69
        with self.assertRaises(ValueError):
            graphics_slot(saved, proof)

    def test_pair_requires_same_project_and_player(self):
        a = dict(player="a", preview="p", sync=True, slot=("slot", ["d", 38, 70]), nodes=616)
        for field in a:
            with patch(compare.__module__ + ".inspect", side_effect=[a, dict(a, **{field: None})]):
                with self.assertRaises(ValueError):
                    compare(None, None, 0)
        with self.assertRaises(ValueError):
            compare(None, None, False)


if __name__ == "__main__":
    unittest.main()
