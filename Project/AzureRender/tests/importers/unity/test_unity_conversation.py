"""Trigger and hour rules come from selectors and serialized activity controllers."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class Conversation(unittest.TestCase):
    def test_hour_bounds_and_selector_roles_are_derived_not_positionally_guessed(self):
        from unity_conversation import time_slots, welcome
        clock = """
            if (now.Hour >= 3 && now.Hour < 13) {return TimeOfDayType.Alpha;}
            if (now.Hour > 12 && now.Hour <= 20) {return TimeOfDayType.Beta;}
            return TimeOfDayType.Omega;"""
        slots = time_slots(clock)
        self.assertEqual(slots, ["Omega"]*3 + ["Alpha"]*10 + ["Beta"]*8 + ["Omega"]*3)
        with self.assertRaises(ValueError):
            time_slots(clock.replace("> 12", "> 11"))
        roles = """
            if (state.IsFirstLogin || state.IsNeedTutorial) { scenarioType = ScenarioType.New; }
            else if (touch && state.TotalLoginCount % 250 == 0) { scenarioType = ScenarioType.Award; }
            else if (elapsedTotalDays <= 3) {
                if (touch) {
                    if (ProbabilityUtility.IsOccurredInPercent(22f)) { scenarioType = GetTimeOfDayScenarioType(); }
                    else { scenarioType = ScenarioType.Touch; }
                } else { scenarioType = ScenarioType.Same; }
            }
            else if (elapsedTotalDays <= 60) { scenarioType = ScenarioType.Later; }
            else { scenarioType = ScenarioType.Year; }"""
        mapping = """
            TimeOfDayProvider.TimeOfDayType.Omega => ScenarioType.O,
            TimeOfDayProvider.TimeOfDayType.Beta => ScenarioType.B,
            TimeOfDayProvider.TimeOfDayType.Alpha => ScenarioType.A,"""
        names = "B A O Year Touch Later Same New Award".split()
        chapters = [{"type": name, "id": name.lower(), "rows": [{"text": "v"}]} for name in names]
        program = welcome(roles, mapping, slots, chapters)
        self.assertEqual(program["chance"], 22)
        self.assertEqual(program["milestone"], 250)
        self.assertEqual(program["windows"], [{"days": 3, "type": "Touch"}, {"days": 60, "type": "Later"}])
        self.assertEqual(program["otherwise"], "Year")
        self.assertEqual(program["hours"][13], "B")
        self.assertEqual(program["same"], "Same")
        self.assertEqual(program["pools"]["New"], [8])
        with self.assertRaises(ValueError):
            welcome(roles, mapping, slots, chapters[:-1])
        with self.assertRaises(ValueError):
            welcome(roles.replace("<= 60", "<= 1"), mapping, slots, chapters)
        with self.assertRaises(ValueError):
            welcome(roles.replace("22f", "110f"), mapping, slots, chapters)

    def test_chatter_limits_are_bounded(self):
        from unity_conversation import limits
        fields = dict(_talkLotteryDelaySecondsMin="3.5", _talkLotteryDelaySecondsMax="10",
                      _oneBreakSelfTalkMax="2", _resetDelaySeconds="5", _selfTalkProbability="30")
        self.assertEqual(limits(fields), {"lo": 3.5, "hi": 10, "reset": 5, "chance": 30, "limit": 2})
        for k, v in (("_oneBreakSelfTalkMax", "NaN"), ("_selfTalkProbability", "101"),
                     ("_talkLotteryDelaySecondsMax", "1"), ("_resetDelaySeconds", "-1")):
            with self.assertRaises(ValueError):
                limits(dict(fields, **{k: v}))

    def test_reaction_pools_use_selected_cases_and_exact_episodes(self):
        from unity_conversation import reactions, special_pool
        selector = """
            public (ScenarioType scenarioType, int episodeNumber) GetNextSampleSelection(TimeOfDayType hour) {
                if (ProbabilityUtility.IsOccurredInPercent(72f)) {
                    return (scenarioType: GetPeriod(hour), episodeNumber: next);
                }
                return (scenarioType: ScenarioType.Common, episodeNumber: next2);
            }
            private static ScenarioType GetPeriod(TimeOfDayType hour) {
                return hour switch { TimeOfDayProvider.TimeOfDayType.Late => ScenarioType.Nightly,
                    TimeOfDayProvider.TimeOfDayType.Soon => ScenarioType.Dawn, _ => ScenarioType.Dawn, };
            }
        """
        rows = [dict(type=kind, rows=[{"text": "label"}], episode=n)
                for n, kind in enumerate(["Common", "Dawn", "Nightly", "Inline", "Inline"], 1)]
        rule, pools = reactions(selector, {"talk": "GetNextSampleSelection"}, ["Late"] * 24, rows)
        self.assertEqual(rule["talk"], {"chance": 72, "default": "Common", "hours": ["Nightly"] * 24})
        self.assertEqual(pools["Nightly"], [3])
        with self.assertRaises(ValueError):
            reactions(selector, {"talk": "Bad"}, ["Late"] * 24, rows)
        source = """
            _episodeList.Setup(4, 5);
            if (now.Hour != 7 || now.Minute > 24) { return false; }
            return ProbabilityUtility.IsOccurredInPercent(23f);
            return ScenarioType.Inline;
        """
        self.assertEqual(special_pool(source, rows), {"pool": [4,5], "chance": 23, "hour": 7, "untilMinute": 24})
        for malformed in (source.replace("4, 5", "4, 6"), source.replace("7 ||", "27 ||"),
                          source.replace(">", "<"), source.replace("!=", "==")):
            with self.assertRaises(ValueError):
                special_pool(malformed, rows)

    def test_worked_seconds_and_pomodoro_choices_use_master_values(self):
        from unity_catalog import _work_talk
        from unity_conversation import schedules, departure
        fields = dict(maxTalkProbability=".6", maxWorkedMinutes="6", _pomodoroChoiceTalkAvailableTimeMinutes="40")
        self.assertEqual(_work_talk(fields), {"maximum": .6, "ramp": 360, "seconds": 2400})
        for k, value in (("maxTalkProbability", "NaN"), ("maxWorkedMinutes", "0"),
                         ("_pomodoroChoiceTalkAvailableTimeMinutes", "-1")):
            with self.assertRaises(ValueError):
                _work_talk(dict(fields, **{k: value}))
        cs = {"parent": "_child=new Child();if(_child.IsNeedPlayVoice()){}",
              "other": "_length=new Work();_a=2700f;_b=5400f;"
                       "if(_totalWorkedSeconds>=_a&&_totalWorkedSeconds<_b&&_length.IsNeedPlayVoice()){}",
              "Child": "_episodeList.Setup(4,4);if(now.Hour!=19)return;"
                       "return ProbabilityUtility.IsOccurredInPercent(21f);return ScenarioType.AtNight;",
              "Work": "_episodeList.Setup(1,1);if(_playedDate==DateTime.Now.Date)return;"
                      "return ProbabilityUtility.IsOccurredInPercent(11f);return ScenarioType.OffDuty;",
              "End": "returnScenarioType.Leave;helper.GameEndTalkData.ExitRule;"
                     "if(span.TotalHours<(double)_talkData.MinHours)returnfalse;"}
        rows = [{"type": name, "episode": index, "rows": [{"text": "x"}]}
                for name,index in (("OffDuty", 1),("AtNight", 4))]
        data = schedules({"current": "parent", "worked": "other"}, cs.__getitem__, rows)
        self.assertEqual(data[1], {"min": 2700, "max": 5400, "chance": 11, "pool": [1]})
        source = "_one=new End();if(_one.IsNeedPlayVoice()){}"
        end = departure(source, cs.__getitem__, {"farewell": {"exitRule": {"minHours": 8, "selectionProbability": 6}}})
        self.assertEqual(end, [{"type": "Leave", "chance": 6, "min": 28800}])
