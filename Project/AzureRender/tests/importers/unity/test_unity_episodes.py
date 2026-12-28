"""Progression is compiled from sequence and timer rules, never chapter names."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_episodes import progression


SOURCES = {
    "progress": """
    float nextEpisodeNumber = FinishReadMainEpisodeNumber + 1f;
    x.Scenario == ScenarioType.Serial && x.EpisodeNumber == nextEpisodeNumber;
    if (NextEpisodeNumber == 2f) { if (CanShowConnectionLostNextEpisode) return true; }
    else if (NextEpisodeNumber > FinishReadMainEpisodeNumber && currentLevel >= NextEpisodeUnlockLevel) return true;
    """,
    "countup": "await _timerCoreService.CompleteTimer(data.CurrentWorkSeconds < 20.0);",
    "timer": """
    if (direction.IsConnectionLost() && direction.IsPossibleReconnect() && !isTimerSkiped) {}
    if (currentLevel >= 5 && finishReadMainEpisodeNumber < 2f) {
        data.LastStoryUnlockWorkSeconds += data.CurrentWorkSeconds; }
    if (data.LastStoryUnlockWorkTime.TotalMinutes >= 12.5) {}
    """,
    "defect": "bool IsPossibleReconnect() { return data.CurrentLevel >= 5; }",
    "reader": """
    if ((uint)(decorationType - 6) <= 1u && item.GetLockState(DecorationService.DecorationSkinType.Blue).IsLocked.CurrentValue)
        if (data.IsLatestMainEpisode(row.EpisodeNumber)) {isSave = true;}
    """,
}


class EpisodeRulesTest(unittest.TestCase):
    def setUp(self):
        def chapter(i, key, skin):
            return dict(id=key, type="Serial", episode=i, level=i+3,
                        rows=[dict(op="ChangeLayout", args=[skin]), dict(op="Text", text="x")])
        self.master = dict(chapters=[chapter(2, "third", "Blue"), chapter(1, "first", "Green")],
                           skins=[dict(id=i, key=k, slot=4, access=dict(kind="story", chapter="third"))
                                  for i, k in [(6, "Green"), (7, "Blue")]])

    def test_keyed_sequence_and_reconnect(self):
        plan = progression(SOURCES, self.master)
        self.assertEqual(plan["main"], [2, 1])
        self.assertEqual(plan["gate"], dict(episode=2, level=5, accumulated=750, countup=20))
        self.assertEqual(plan["layout"], dict(slot=4, unlock="third", choices={"first": "Green", "third": "Blue"}))

    def test_no_partial_rule_on_source_drift(self):
        with self.assertRaises(ValueError):
            progression(dict(SOURCES, timer=SOURCES["timer"].replace(">= 5", ">= 8")), self.master)
        self.master["chapters"][0]["episode"] = 3
        with self.assertRaises(ValueError):
            progression(SOURCES, self.master)

    def test_unrelated_unlock_never_forces_a_skin(self):
        self.master["skins"][0]["slot"] = 2
        with self.assertRaises(ValueError):
            progression(SOURCES, self.master)


class SerialInputs(unittest.TestCase):
    def test_keep_activity_ids_and_rows_when_replaying_only_main_progress(self):
        from episode_evidence import serial_inputs
        calendar = {"countdown": {"index": 3}, "ordered": [{"index": 2}]}
        books = [{"id": key, "rows": [{"op": "Text"}]} for key in ("serial", "birthday", "midnight")]
        master = dict(episodes=dict(main=[1], calendar=calendar), chapters=books, economy={}, skins=[], environments=[])
        self.assertEqual(serial_inputs(master)["chapters"], books)
        for empty in ({}, {"id": "midnight"}, {"id": "serial", "rows": [{"op": "Text"}]}):
            with self.assertRaises(ValueError):
                serial_inputs(dict(master, chapters=books[:2]+[empty]))

    def test_require_same_owner_and_signal_parameters(self):
        from episode_evidence import current_signal
        keys = ("flow", "ramp", "ramp2", "timeline")
        signal = dict(parameters={"_Ratio": 0., "_DotScale": 1.}, colors={"_Color": [1., 0., 0., 1.]},
                      stop=0., textures={k: {"asset": k} for k in keys})
        fields = dict(ratio=0., dotScale=1., color=[1., 0., 0.], **{k: k for k in keys})
        parts = {"azure.script": {"data": {"enabled": True}}, "azure.screen-signal": {"data": fields}}
        scene = {"nodes": [{"id": "hud", "components": parts}]}
        self.assertEqual(current_signal(scene, signal)["node"], "hud")
        for key, value in (("ratio", 1.), ("timeline", "ramp"), ("color", [0., 0., 0.])):
            parts["azure.screen-signal"]["data"] = dict(fields, **{key: value})
            with self.assertRaisesRegex(ValueError, "Mismatched"):
                current_signal(scene, signal)
        del parts["azure.screen-signal"]
        with self.assertRaisesRegex(ValueError, "owner"):
            current_signal(scene, signal)
