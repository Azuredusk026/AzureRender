"""Compile motion speech from the attached behaviour, including the authored random branch."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_motion_speech import motion_speech

SOURCE = """
private enum Kind { Muted, Random, A, B }
private Kind _voicePlayKind = Kind.Random;
private bool IsCanPlayMotionVoice() {
    if (!SaveDataManager.Instance.SettingData.IsPlaySelfTalk.Value) {return false;}
    if ((DateTime.Now - _voice.LastVoiceDateTime).TotalSeconds < 3.75) {return false;}
    return true;
}
public void Smile(){
    if (!IsCanPlayMotionVoice()) {return;}
    int num=0;
    switch (_voicePlayKind) {
        case Kind.Random:
            if(UnityEngine.Random.Range(1,101)<=ThinkChance){num=UnityEngine.Random.Range(4,6);}
            break;
        case Kind.A:num=4;break;
        case Kind.B:num=5;break;
    }
    if(num!=0){_facility.WantPlayVoiceTextScenario(ScenarioType.Expression,num);_onPlayMotionVoice.OnNext(Unit.Default);}
}
public void Surprise(){
    int episodeNumber=8;
    _facility.WantPlayVoiceTextScenario(ScenarioType.Expression,episodeNumber);
    _onPlayMotionVoice.OnNext(Unit.Default);
}
public void Drink(){
    int num=0;Kind mode=_voicePlayKind;
    if((uint)(mode-1)<=1u){num=4;}
    if(num!=0){_facility.WantPlayVoiceTextScenario(ScenarioType.Expression,num);_onPlayMotionVoice.OnNext(Unit.Default);}
}
"""


def master():
    return dict(chapters=[dict(episode=n, type="Expression", rows=[dict(op="VoiceText", text=str(n))])
                          for n in [5, 8, 4]], voices={str(n): "assets:/voice.wav" for n in [5, 8, 4]})


class MotionSpeech(unittest.TestCase):
    def test_default_mode_and_event_names_follow_program_and_master(self):
        rules = motion_speech(SOURCE, {"ThinkChance": "27", "SmileChance": "98"},
                              {"Smile", "Surprise", "Drink", "Unused"}, master())
        self.assertEqual(rules["Smile"], dict(cooldown=3.75, chance=27, choices=[3, 1]))
        self.assertEqual(rules["Surprise"], dict(choices=[2]))
        self.assertEqual(rules["Drink"], dict(choices=[3]))
        self.assertNotIn("Unused", rules)

    def test_reject_unknown_policy_missing_assets_and_unbound_probability(self):
        for bad in (SOURCE.replace("num=4;", "num=11;"), SOURCE.replace("< 3.75", "> 3.75"),
                    SOURCE.replace("Kind.Random;", "Kind.Muted;"), SOURCE.replace("1,101", "0,101")):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                motion_speech(bad, {"ThinkChance": 55}, {"Smile", "Drink"}, master())
        for chance in (None, 130, -1):
            with self.assertRaises(ValueError):
                motion_speech(SOURCE, {"ThinkChance": chance}, {"Smile"}, master())
        bad = master()
        del bad["voices"]["8"]
        with self.assertRaises(ValueError):
            motion_speech(SOURCE, {}, {"Surprise"}, bad)
