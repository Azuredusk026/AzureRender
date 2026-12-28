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
