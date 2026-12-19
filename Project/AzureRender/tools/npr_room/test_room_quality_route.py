"""Guard the installed Room graphics route against silent fallback and stale slot evidence."""

from copy import deepcopy
import unittest
from unittest.mock import patch

from .room_quality_route import LEVELS, RESOLVES, allocations, compare, graphics_slot, route_passes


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


def route(first, tier):
    visits = LEVELS[:-1] + [LEVELS[-1]] * (33 if first else 21)
    frames, timing = [], []
    for i, level in enumerate(visits, 1):
        frames.append(dict(frame=i, levelReference=level, scriptErrors=[], presentationErrors=[], loadError=""))
        names = ["character-main", "character-opaque-depth", "post-process-hud", "capture"]
        if tier:
            names.extend(sorted(RESOLVES))
        if not first or i > len(visits) - 7:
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
