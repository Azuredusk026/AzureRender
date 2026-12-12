"""Regression cases for Player log boundaries and measurement comparability."""
import copy
import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from measure_player_startup import parse_log
from report_player_startup import aggregate, read_samples


class StartupTests(unittest.TestCase):
    def setUp(self):
        self.row = {
            "argv": ["probe", "--width", "1280", "--height", "720", "--save-root", "one",
                     "--validation-endpoint", "one/endpoint.json"],
            "playerSHA256": "a", "projectSHA256": "p", "profileSHA256": {"seed": "fixed"},
            "pacing": {"maximumRate": 60, "focused": False}, "surface": {"vsync": False},
            "spawnedMs": 2, "endpointMs": 5, "queryTimeouts": 0, "pid": 1,
            "ready": {"ms": 100, "frame": 6, "level": "main", "loading": False},
            "sampling": [1280, 720], "cleanExit": True, "events": [], "preparations": [],
            "clicks": [{"startMs": 100 + t, "ackMs": 106 + t, "savedMs": 113 + t,
                        "stateFrame": 8 + t, "ackLatencyMs": 6, "persistLatencyMs": 13}
                       for t in range(0, 500, 50)],
        }

    def test_parse_repeated_preparations(self):
        messages = [
            "Starting logical device",
            "Scene load CPU preparation: 12.5 ms, materialPixelBytes=128, reusedProfiles=5",
            "Scene material progress: resource=16, mipMs=2.0, uploadMs=1.1",
            "Scene material progress: resource=21, mipMs=3.0, uploadMs=2.2",
            "Scene load pipelines: 9.0 ms",
            "Scene load CPU preparation: 2.2 ms, materialPixelBytes=128, reusedProfiles=9",
            "Scene material progress: resource=21, mipMs=3.3, uploadMs=2.1",
            "Scene load pipelines: 8.5 ms",
        ]
        log = [f"[{1100+i}][info][render][code=0] {msg}" for i, msg in enumerate(messages)]
        stages = parse_log(log, 1000)
        self.assertEqual(stages["events"][0]["ms"], 100)
        first, second = stages["preparations"]
        self.assertEqual(first["mipMs"], 3.0)
        self.assertEqual(first["pipelines"], 9.0)
        self.assertEqual(second["reusedProfiles"], 9)
        self.assertEqual(second["CPU preparation"], 2.2)

    def test_allow_changed_executable_only_across_groups(self):
        other = copy.deepcopy(self.row)
        other.update(playerSHA256="b", pid=2)
        other["argv"][0] = "candidate"
        other["argv"][-1] = "second/endpoint.json"
        other["argv"][-3] = "second"
        data = aggregate({"a": [("one", self.row)], "b": [("two", other)]}, 1)
        self.assertEqual(data["groups"]["b"]["extents"]["1280x720"]["median"]["firstSavedMs"], 113)
        with self.assertRaises(ValueError):
            aggregate({"a": [("one", self.row), ("two", other)]}, 2)

    def test_reject_invalid_samples(self):
        for change in [{"cleanExit": False}, {"sampling": [1280, 800]}, {"profileSHA256": {}},
                       {"surface": {"vsync": True}}, {"projectSHA256": "other"},
                       {"clicks": []}, {"interaction": {"toggle": "different"}}]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                aggregate({"a": [("one", self.row), ("two", dict(self.row, **change))]}, 2)
        with self.assertRaises(ValueError):
            aggregate({"a": [("one", self.row), ("one", self.row)]}, 2)
        with self.assertRaises(ValueError):
            aggregate({"a": [("one", self.row)]}, 2)

    def test_reject_corrupted_click_times(self):
        for fields in ({"ackLatencyMs": 100}, {"startMs": 101, "ackLatencyMs": 55, "persistLatencyMs": 62}):
            changed = copy.deepcopy(self.row)
            changed["clicks"][1].update(fields)
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                aggregate({"a": [("one", changed)]}, 1)

    def test_group_interaction_must_match(self):
        action = {"toggle": "sound", "slot": "audio", "original": False, "alternate": True}
        with TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "sample").mkdir()
            spec = root / "spec.json"
            spec.write_text(json.dumps(action))
            (root / "sample/result.json").write_text(json.dumps(dict(self.row, interaction=action)))
            self.assertEqual(read_samples(root)[0][1]["interaction"], action)
            spec.write_text(json.dumps(dict(action, slot="music")))
            with self.assertRaises(ValueError):
                read_samples(root)


if __name__ == "__main__":
    unittest.main()
