import copy
import unittest

from prepare_atrium_controls import apply_logistics_phase


class LogisticsPhaseTests(unittest.TestCase):
    def setUp(self):
        self.animator = {"asset": "dynamics:/down_b_s04.json", "state": "flow", "crossfade": 0, "locomotion": False}
        self.scene = {"nodes": [{"id": "moving-logistics-down_b_s04", "resourceId": "moving-logistics-down_b_s04",
                                 "components": {"azure.animator": {"data": self.animator}}}],
                      "resources": [{"id": "moving-logistics-down_b_s04", "asset": "dynamics:/down_b_s04.glb"}]}
        from fit_captured_emitter_phase import make_patch
        self.patch = make_patch(copy.deepcopy(self.scene), {"file": "down_b_s04.glb"}, "moving-logistics-down_b_s04", 0.8172543933990468)

    def test_qualified_phase(self):
        apply_logistics_phase(self.scene, self.patch)
        self.assertEqual(self.animator["startTime"], self.patch[-1]["value"])

    def test_changed_precondition_does_not_modify_scene(self):
        self.animator["state"] = "new"
        original = copy.deepcopy(self.scene)
        with self.assertRaises(ValueError):
            apply_logistics_phase(self.scene, self.patch)
        self.assertEqual(self.scene, original)


if __name__ == "__main__":
    unittest.main()
