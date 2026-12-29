"""Exercise independent replay checks with an authored character's three-state gesture."""
import engine_paths
from copy import deepcopy
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from animation_replay_checks import check_audio, check_sequence, check_weights, review


SEQUENCE = {
    "expected": [
        {"state": "gesture-end", "entryWindowSeconds": [0, 0]},
        {"state": "base", "entryWindowSeconds": [0.1, 0.1]},
        {"state": "nod", "entryWindowSeconds": [0.15, 0.15]},
    ],
    "observed": [
        {"frame": 0, "seconds": 0, "state": "gesture-end"},
        {"frame": 1, "seconds": 0.05, "state": "gesture-end"},
        {"frame": 2, "seconds": 0.1, "state": "base"},
        {"frame": 3, "seconds": 0.15, "state": "nod"},
    ],
}
WEIGHTS = {
    "tolerance": 0.0001,
    "reference": [
        {"frame": 2, "weights": {"blink": 0.4, "mouth": 0}},
        {"frame": 3, "weights": {"blink": 0.7, "mouth": 0}},
    ],
    "observed": [
        {"frame": 2, "weights": {"blink": 0.40001, "mouth": 0}},
        {"frame": 3, "weights": {"blink": 0.7, "mouth": 0}},
    ],
}
AUDIO = {
    "clock": "ordinary",
    "toleranceSeconds": 0.05,
    "expected": [{"cue": "line-a", "seconds": 0.4}, {"cue": "line-b", "seconds": 0.5}],
    "observed": [{"cue": "line-a", "seconds": 0.42}, {"cue": "line-b", "seconds": 0.48}],
}


class AnimationReplayChecksTests(unittest.TestCase):
    def test_three_state_sequence_accepts_repeated_samples_and_records_entry_frames(self):
        result = check_sequence(SEQUENCE)
        self.assertEqual(result["status"], "passed")
        self.assertEqual([r["frame"] for r in result["entries"]], [0, 2, 3])

    def test_missing_or_extra_transition_fails(self):
        for changes in ({2: "gesture-end"}, {1: "extra"}):
            with self.subTest(changes=changes):
                payload = deepcopy(SEQUENCE)
                for index, state in changes.items():
                    payload["observed"][index]["state"] = state
                self.assertEqual(check_sequence(payload)["status"], "failed")

    def test_correct_order_with_late_transition_fails(self):
        payload = deepcopy(SEQUENCE)
        payload["observed"][-1]["seconds"] = 0.18
        result = check_sequence(payload)
        self.assertEqual(result["status"], "failed")
        self.assertEqual(result["timingFailures"][0]["frame"], 3)

    def test_reference_checks_weights_and_requires_every_sample(self):
        self.assertEqual(check_weights(WEIGHTS)["status"], "passed")
        payload = deepcopy(WEIGHTS)
        payload["observed"][1]["weights"]["mouth"] = 0.02
        result = check_weights(payload)
        self.assertEqual(result["status"], "failed")
        self.assertEqual(result["worst"]["channel"], "mouth")
        payload["tolerance"] = result["worst"]["error"]
        self.assertEqual(check_weights(payload)["status"], "failed")
        payload["observed"].pop()
        self.assertEqual(check_weights(payload)["status"], "failed")
        payload = deepcopy(WEIGHTS)
        del payload["observed"][0]["weights"]["mouth"]
        self.assertEqual(check_weights(payload)["status"], "failed")

    def test_audio_requires_ordinary_clock_and_per_cue_timing(self):
        self.assertEqual(check_audio(AUDIO)["status"], "passed")
        payload = deepcopy(AUDIO)
        payload["observed"][0]["seconds"] = 0.3
        self.assertEqual(check_audio(payload)["status"], "failed")
        payload["clock"] = "fixed-capture"
        self.assertEqual(check_audio(payload)["status"], "unavailable")

    def test_cli_writes_results_for_other_checks_when_sequence_fails(self):
        payload = deepcopy(SEQUENCE)
        payload["observed"].pop()
        with tempfile.TemporaryDirectory() as tmp:
            directory = Path(tmp)
            paths = {key: directory / (key + ".json") for key in ("sequence", "weights", "audio")}
            for name, data in {"sequence": payload, "weights": WEIGHTS, "audio": AUDIO}.items():
                paths[name].write_text(json.dumps(data), encoding="utf-8")
            report = directory / "report.json"
            command = [sys.executable, "-B", str((engine_paths.TOOLS / 'animation_replay_checks.py'))]
            for key, path in paths.items():
                command.extend(["--" + key, str(path)])
            outcome = subprocess.run([*command, "--output", str(report)], capture_output=True, text=True, check=False)
            self.assertEqual(outcome.returncode, 1, outcome.stderr)
            checks = json.loads(report.read_bytes())
            self.assertEqual([checks[key]["status"] for key in paths], ["failed", "passed", "passed"])

            paths["sequence"].write_text("{", encoding="utf-8")
            checks = review(paths["sequence"], paths["weights"], None)
            self.assertEqual([checks[key]["status"] for key in paths], ["failed", "passed", "unavailable"])


if __name__ == "__main__":
    unittest.main()
