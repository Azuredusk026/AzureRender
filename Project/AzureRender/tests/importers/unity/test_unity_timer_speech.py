"""Compile timer phase policies and master-backed voice selection without episode literals."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_timer_speech import selector, dispatch, timer_routes


NORMAL = """
public bool IsNeedPlayVoice(){return true;}
private void Setup(){_pomodoroVoiceList.Setup(1,2); _countupVoiceList.Setup(1,1);}
public int TakeNextVoice(){
 case TimerMode.Pomodoro: num=_pomodoroVoiceList.GetNext(); break;
 case TimerMode.Countup: num=_countupVoiceList.GetNext(); break;
 RemoveDuplicationVoice(localizeId);return num;
}
public ScenarioType GetScenarioType(){
 if (SaveDataManager.Instance.PomodoroData.CurrentTimerMode==TimerMode.Countup){
  return ScenarioType.Counter;
 }
 return ScenarioType.Interval;
}
private void RemoveDuplicationVoice(string id){
 _pomodoroVoiceList.RemoveFromList(idx); _countupVoiceList.RemoveFromList(idx2);
}
"""
MIDWAY = """
public void Setup(){
 _voiceData=objects.GamePomodoroVoiceData.OtherData;
 _voiceList.Setup(1,1);
}
public bool IsNeedPlayVoice(){
 if(SaveDataManager.Instance.PomodoroData.CurrentTimerMode==TimerMode.Countup){return false;}
 if(!_pomodoroService.IsLastPomodoroFinishedMidway){return false;}
 if(!ProbabilityUtility.IsOccurredInPercent(_voiceData.SelectionProbability)){return false;}
 return true;
}
public int TakeNextVoice(){int next=_voiceList.GetNext();_voiceList.UseNext();return next;}
public ScenarioType GetScenarioType(){return ScenarioType.Reset;}
"""
ORDER = """
private ITalkSelector _normal=new Simple();
private ITalkSelector _mid=new Cut();
public ScenarioInfo Query(){
 ITalkSelector talkSelector=null;
 if(_mid.IsNeedPlayVoice()){talkSelector=_mid;}
 else if(_normal.IsNeedPlayVoice()){talkSelector=_normal;}
 if(talkSelector!=null){return new ScenarioInfo(talkSelector.GetScenarioType(),talkSelector.TakeNextVoice());}
 return null;
}
"""
TABLE = {"otherData": {"selectionProbability": 24}, "midwayFinishVoiceData": {"selectionProbability": 76}}
BOOKS = [{"type": kind, "episode": episode, "rows": [{"text": key}]}
         for kind, episode, key in [("Counter", 1, "x"), ("Reset", 1, "cut"),
                                    ("Interval", 1, "x"), ("Interval", 2, "z")]]


class TimerSelectionTests(unittest.TestCase):
    def test_routes_and_pool_ranges(self):
        self.assertEqual(dispatch(ORDER, "Query"), ["Cut", "Simple"])
        self.assertEqual(selector(NORMAL, TABLE, BOOKS), {"interval": [3, 4], "elapsed": [1]})
        rule = selector(MIDWAY, TABLE, BOOKS)
        self.assertEqual(rule, {"interval": [2], "when": "midway", "chance": 24})

    def test_source_priority_and_unsupported_guards(self):
        with self.assertRaises(ValueError):
            dispatch(ORDER.replace("talkSelector=_mid;", "talkSelector=_normal;"), "Query")
        for source in (MIDWAY.replace("IsLastPomodoroFinishedMidway", "Unknown"),
                       MIDWAY.replace("return true;", "if (extra){return false;} return true;"),
                       MIDWAY.replace("OtherData", "BadSource")):
            with self.subTest(source=source), self.assertRaises(ValueError):
                selector(source, TABLE, BOOKS)

    def test_reject_incomplete_or_duplicate_pool(self):
        for source, books in [(NORMAL, BOOKS[:-1]), (NORMAL, BOOKS+[BOOKS[-1]]),
                              (NORMAL, BOOKS[:-1]+[dict(BOOKS[-1], rows=[{"text": "x"}])]),
                              (NORMAL.replace("_countupVoiceList.RemoveFromList(idx2);", ""), BOOKS)]:
            with self.subTest(source=source), self.assertRaises(ValueError):
                selector(source, TABLE, books)

    def test_actual_ai_routes_drive_each_phase(self):
        source = "".join(f"{mode}Service.{kind}.{state}=>_pomodoroVoiceSelector.{fn}(),"
                         for mode, kind in [("Pomodoro", "PomodoroType"), ("Countup", "CountupTimerType")]
                         for state, fn in [("Work", "A"), ("Break", "B"), ("Complete", "C")])
        self.assertEqual(timer_routes(source), {"begin": "A", "rest": "B", "finish": "C"})
        with self.assertRaises(ValueError):
            timer_routes(source.replace("Work=>_pomodoroVoiceSelector.A", "Work=>_pomodoroVoiceSelector.D", 1))
