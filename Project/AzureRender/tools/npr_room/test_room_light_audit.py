"""Registered light and runtime override checks, independent of project assets."""

from copy import deepcopy
import json
from pathlib import Path
import tempfile
import unittest

from tools.npr_room.room_light_audit import audit, enabled_lights, omit_light


class LightAuditTests(unittest.TestCase):
    def setUp(self):
        self.level = dict(nodes=[
            dict(id="mount", components={"azure.light-control": dict(data=dict(enabled=True)),
                                         "azure.transform": dict(data={})}),
            dict(id="sun", components={"azure.transform": dict(data={})})],
            lights=[dict(id="room-phase-night-unity-light-7", nodeId="mount", enabled=True),
                    dict(id="fill", nodeId="sun", enabled=True)])
        self.key = self.level["lights"][0]["id"]

    def test_isolated_light_preserves_input_and_supports_plain_nodes(self):
        original = deepcopy(self.level)
        for key in (self.key, "fill"):
            result = omit_light(self.level, key)
            self.assertEqual(set(enabled_lights(result)), {self.key, "fill"} - {key})
            with self.assertRaises(ValueError):
                omit_light(result, key)
        self.assertEqual(self.level, original)

    def test_detects_runtime_override_and_ambiguous_binding(self):
        self.level["lights"][0]["enabled"] = False
        with self.assertRaisesRegex(ValueError, "Inconsistent"):
            enabled_lights(self.level)
        self.level["lights"][0]["enabled"] = True
        self.level["nodes"].append(self.level["nodes"][0])
        with self.assertRaisesRegex(ValueError, "Expected one"):
            enabled_lights(self.level)

    def test_shared_switch_cannot_silently_mute_another_light(self):
        self.level["lights"][1]["nodeId"] = "mount"
        with self.assertRaises(ValueError):
            omit_light(self.level, self.key)

    def test_phase_activation_is_allowed_but_color_drift_is_rejected(self):
        with tempfile.TemporaryDirectory() as folder:
            ref, live, still = [Path(folder)/key for key in ("frame", "live", "still")]
            ref.write_text(json.dumps(dict(weather="Night", frame=4, simulationTime=.1,
                environment={}, position=[], lights=[dict(id=7, enabled=True)])))
            still.write_text(json.dumps(self.level))
            self.level["lights"][0]["enabled"] = False
            live.write_text(json.dumps(self.level))
            result = audit(ref, live, still, {})
            self.assertIsNone(result["lights"]["fill"]["source"])
            self.assertEqual(result["lights"][self.key]["source"]["id"], 7)
            self.level["lights"][0]["color"] = [1, 0, 0]
            live.write_text(json.dumps(self.level))
            with self.assertRaisesRegex(ValueError, "light drift"):
                audit(ref, live, still, {})
