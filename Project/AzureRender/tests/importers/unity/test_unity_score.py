"""Audio cues use published durations, project settings and voice pools, never chapter numbers."""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))


SOURCE = """
    // bool isLoop = _playingScenarioGroupID != "ignored";
    float volumeRatio = next.Arg2;
    if (volumeRatio == 0f) {volumeRatio = 1f;}
    float fadeSeconds = float.Parse(next.Arg4);
    if (fadeSeconds == 0f) {fadeSeconds = 1.25f;}
    PlayMusicFadeIn(nextMusic, volumeRatio, startSeconds, fadeSeconds);
    Instance.FadeFromCurrentVolume(_playingMusicData.AudioClipName, 1.75f, 0f, callback);
    bool isLoop = _playingScenarioGroupID != "last";
    arg = ((arg != 0f) ? Mathf.Clamp(arg, 0f, 1f) : 0.45f);
    PlayAmbientBGMFadeIn(ambientSoundMasterData, arg);
    Instance.Fade(playMusicData.AudioClipName, 2f, 0f, volumeRatio);
"""


def row(line, op, *args):
    return dict(line=line, op=op, args=list(args) + ["0"]*(4-len(args)))


class Score(unittest.TestCase):
    def setUp(self):
        self.tracks = [dict(title="Track", asset="assets:/track.ogg")]
        self.primary = dict(title="Piece", guid="song", asset="assets:/song.ogg")
        self.commands = [row(1,"PlayBGM","Piece","0","12.5","22"), row(2,"PlayAmbientBGM","Wind"),
                         row(3,"PlayAmbientBGM","Sea",".6"), row(4,"PlayBGM","Piece",".25"),
                         row(5,"ChangeVolumeBGM","Piece","0","2")]
        self.master = dict(music=[self.primary],direction=[],loops=[dict(key=k, asset=k) for k in ("Wind","Sea")],
                           events=[],chapters=[dict(id="last",rows=self.commands), dict(id="first",rows=[
                               row(6,"TalkLogOnlyPlayBGM","Piece"), row(7,"PlayMusicServiceBGM","Track")])])
        self.durations = {"song":{"seconds":20}}

    def build(self):
        from unity_score import score_plan
        return score_plan(SOURCE,self.master,self.durations,self.tracks,"bed")

    def test_duplicate_music_has_independent_play_parameters_and_ambient_voices(self):
        spec = self.build()
        self.assertEqual(len(spec["beds"]), 2)
        self.assertEqual(spec["beds"][0], "bed")
        self.assertEqual(spec["fadePrevious"], 1.75)
        items = spec["cues"]
        self.assertEqual(items["1"]["offset"], 12.5)
        self.assertEqual(items["1"]["fade"], 22)
        self.assertFalse(items["1"]["loop"])
        self.assertEqual(items["4"]["offset"], 0)
        self.assertEqual(items["4"]["fade"], 1.25)
        self.assertEqual(items["5"]["gain"], 0)
        self.assertEqual(items["1"]["gain"], 1)
        self.assertEqual(items["2"]["gain"], .45)
        self.assertEqual(items["2"]["fade"], 2.)
        self.assertNotEqual(items["2"]["bed"],items["3"]["bed"])
        self.assertTrue(items["6"]["loop"])
        self.assertEqual(items["7"]["track"], 1)

    def test_duration_and_ambiguity_checked_before_publication(self):
        for bad in ("-1","20","nan","inf"):
            self.commands[0]["args"][2] = bad
            with self.assertRaisesRegex(ValueError,"offset"):
                self.build()
        self.commands[0]["args"][2] = "0"
        self.tracks.clear()
        with self.assertRaisesRegex(ValueError,"playlist"):
            self.build()
        self.master["music"].append(dict(self.primary,asset="new"))
        with self.assertRaisesRegex(ValueError,"ambiguous"):
            self.build()
