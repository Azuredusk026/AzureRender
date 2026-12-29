import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import unittest

from verify_host_player_compatibility import HOSTS, ROUTE_FIELDS, focus, release_log, reopen, route, titles


class HostPlayerCompatibilityTests(unittest.TestCase):
    def setUp(self):
        first = dict.fromkeys(ROUTE_FIELDS)
        first.update(camera=[1, 2, 3], focused=True, loadError="", scriptErrors=[], presentationErrors=[])
        self.report = {
            "fixedSteps": 1, "replayedActions": 1, "replayDelayedFrames": 0,
            "levelRevision": 1, "scene": "court", "presentationErrors": [], "scriptErrors": [],
            "routeFrames": [dict(first, frame=1), dict(first, frame=2)],
        }

    def test_preserves_order_and_camera(self):
        candidate = copy.deepcopy(self.report)
        self.assertEqual(route(self.report, candidate), {"frames": 2, "fixedSteps": 1, "actions": 1})
        candidate["routeFrames"][1]["camera"] = [3, 2, 1]
        with self.assertRaisesRegex(ValueError, "Frame 2 camera changed"):
            route(self.report, candidate)
        candidate["routeFrames"].reverse()
        with self.assertRaisesRegex(ValueError, "frame order"):
            route(self.report, candidate)

    def test_rejects_delayed_input(self):
        candidate = dict(self.report, replayDelayedFrames=1)
        with self.assertRaisesRegex(ValueError, "scheduled inputs"):
            route(self.report, candidate)

    def test_preserves_focus_checkpoints(self):
        baseline = {"states": {"editor": ["opened", "closed", "reopened"], "player": ["focused"]}}
        self.assertEqual(focus(baseline, baseline), {"editor": 3, "player": 1})
        candidate = copy.deepcopy(baseline)
        candidate["states"]["editor"].pop()
        with self.assertRaisesRegex(ValueError, "editor focus and reopen"):
            focus(baseline, candidate)

    def test_rejects_window_title_change(self):
        baseline = {host: {"titles": ["AzureRender"], "exitCode": 0} for host in HOSTS}
        self.assertEqual(titles(baseline, baseline)["title"], "AzureRender")
        candidate = copy.deepcopy(baseline)
        candidate["packaged-player"]["titles"] = ["Other"]
        with self.assertRaisesRegex(ValueError, "packaged-player window"):
            titles(baseline, candidate)

    def test_rejects_reopen_drift(self):
        baseline = {"replay": {"statesCompared": {"camera": 0}, "reopen": {"node": "hero", "grounded": True}}}
        self.assertEqual(reopen(baseline, baseline)["actor"], "hero")
        candidate = copy.deepcopy(baseline)
        candidate["replay"]["statesCompared"]["camera"] = 1
        with self.assertRaisesRegex(ValueError, "state differences"):
            reopen(baseline, candidate)

    def test_rejects_missing_release_and_validation_errors(self):
        log = "Allocator after unload: buffers=0 images=0"
        self.assertEqual(release_log(log, log), {"liveBuffers": 0, "liveImages": 0})
        with self.assertRaisesRegex(ValueError, "allocator release"):
            release_log(log, "")
        with self.assertRaisesRegex(ValueError, "Vulkan validation"):
            release_log(log, log + "\nSYNC-HAZARD")


if __name__ == "__main__":
    unittest.main()
