"""Realize timed dialogue from integer transitions and per-clip event payloads."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_voice_timing import motion_cues, timing_plan


AI = """
if(targetNovel.BodyMotion==-7) { immediate=true; _isCanPlayPomodoroVoice=true; }
else { _pomodoroVoicePlayType=int.Parse(targetNovel.Arg1); _isCanPlayPomodoroVoice=_pomodoroVoicePlayType==0; }
public void Beat(int playType) {
    if (_pomodoroVoicePlayType==playType){_isCanPlayPomodoroVoice=true;}
}
"""
READER = """
case CommandType.PomodoroVoiceText:{
    NovelData novelData=_currentNovel;
    if(novelData.Arg2==-2f) {
        await CommandPomodoroVoiceText(novelData);
        _heroineService.OnPlayPomodoroVoice();
        _heroineService.LookInitSlowly();
        _heroineService.InitHeroineFacialAfterDelay(0.28f);
        CommandPomodoroVoiceChangeMotion(novelData);
    }else{
        _heroineService.SettingAdjustTimingVoiceType(int.Parse(novelData.Arg1));
        CommandPomodoroVoiceChangeMotion(novelData);
        isCanceled=await WaitWithTimeout(()=>_heroineService.IsCanPlayPomodoroVoice(),13f,_endStoryCts.Token);
        if(isCanceled){_heroineService.OnEndPomodoroVoice();break;}
        await CommandPomodoroVoiceText(novelData);
        _heroineService.OnPlayPomodoroVoice();
    }
    _heroineService.OnEndPomodoroVoice();
    break;
}
"""


def graph():
    return dict(states=[dict(name="start", clip=3), dict(name="end", clip=8)],
                transitions=[dict(to="start", conditions=[dict(parameter="mode", op="==", value=6)])],
                timeline=[{"from": "start", "to": "end", "afterSeconds": 2., "startSeconds": .1}],
                eventTracks=[dict(clip=3, events=[dict(name="Beat", seconds=.1, intParameter=1, ordinal=2)]),
                             dict(clip=8, events=[dict(name="Beat", seconds=.5, intParameter=2, ordinal=1)])])


class VoiceTiming(unittest.TestCase):
    def test_compile_gates_and_follow_transition_into_another_clip(self):
        plan = timing_plan(AI, READER)
        self.assertEqual((plan["event"], plan["timeout"], plan["skip"], plan["after"]), ("Beat", 13, -7, -2))
        rows = [dict(body=6, args=[k, "0"]) for k in ["1", "2"]]
        rows.extend([dict(body=-7, args=["1", "0"]), dict(body=6, args=["9", "-2"])])
        track = motion_cues(graph(), "mode", rows, plan, lambda clip: 3)["6"]
        self.assertEqual(track["state"], "start")
        self.assertEqual(track["markers"]["2"]["clip"], 8)
        self.assertEqual(track["markers"]["1"]["ordinal"], 2)
        self.assertAlmostEqual(track["duration"], 4.9)

    def test_refuse_stale_inaccessible_ambiguous_or_missing_cues(self):
        for bad in range(4):
            plan = timing_plan(AI, READER)
            data = graph()
            if bad == 0:
                data["timeline"][0]["startSeconds"] = .7
            if bad == 1:
                data["transitions"][0]["conditions"][0]["value"] = 5
            if bad == 2:
                data["eventTracks"][-1]["events"] *= 2
            if bad == 3:
                data["timeline"] = []
            with self.assertRaises(ValueError):
                motion_cues(data, "mode", [dict(body=6, args=["2", "0"])], plan, lambda _: 3)

    def test_unknown_source_order_is_rejected(self):
        for src in (READER.replace("Arg1", "Arg3"), READER.replace("13f", "-1f"),
                    READER.replace("CommandPomodoroVoiceChangeMotion(novelData);", "")):
            with self.assertRaises(ValueError):
                timing_plan(AI, src)
