import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))

from unity_defect import noise_routes


def controller(label, name):
    return f"""
        _directionService.{label}.PowerRatio.Subscribe((float ratio) => {{
            if (_directionService.GamePlayingDefect.IsAlwaysNoise()) {{ Stop{name}SE(); }}
            else if (ratio == 0f) {{ Stop{name}SE(); }}
            else if (ratio != 0f) {{ float volumeRate = ratio * _{label}Gain; Play{name}SE(volumeRate); }}
        }}).AddTo(this);
        public void Play{name}SE(float volumeRate = 1f) {{
            _ambientSeService.Play(new AmbientSeParam {{
                AmbientSeSound = AmbientSeType.{name}Sound,
                IsAllowsDuplicate = false, VolumeRate = volumeRate
            }});
        }}
        public void Stop{name}SE() {{ _ambientSeService.Stop(AmbientSeType.{name}Sound); }}
    """


class DefectTests(unittest.TestCase):
    def setUp(self):
        self.labels = ("Glitch", "MonochromeNoise", "ScreenMove", "BlackOut")
        self.code = "".join(controller(label, f"Key{i}") for i, label in enumerate(self.labels))
        self.props = {"_"+name+"Gain": str(i+.125) for i, name in enumerate(self.labels)}
        self.sounds = [dict(key=f"Key{i}Sound", asset=f"{i}.wav") for i in range(4)]

    def test_controls_match_the_subscribed_parameter_and_serialized_rate(self):
        plan = noise_routes(self.code, self.props, self.sounds)
        self.assertEqual(len(plan), 4)
        self.assertEqual(plan["azure.screen-noise"]["field"], "opacity")
        self.assertEqual(plan["azure.screen-noise"]["sound"], "Key1Sound")
        self.assertEqual(plan["azure.screen-move"]["rate"], 2.125)
        self.assertEqual(plan["azure.screen-glitch"]["field"], "ratio")
        self.assertEqual(len({row["node"] for row in plan.values()}), 4)

    def test_reject_unresolved_sound_collisions_and_mismatched_shutdown(self):
        for before, after in (("IsAllowsDuplicate = false", "IsAllowsDuplicate = true"),
                              (".Stop(AmbientSeType.Key2Sound)", ".Stop(AmbientSeType.Other)"),
                              (".Glitch.PowerRatio", ".ScreenMove.PowerRatio")):
            with self.subTest(error=before), self.assertRaises(ValueError):
                noise_routes(self.code.replace(before, after), self.props, self.sounds)
        with self.assertRaises(ValueError):
            noise_routes(self.code, self.props, self.sounds[:2])
        for value in ("NaN", -1, 11):
            with self.subTest(rate=value), self.assertRaises(ValueError):
                noise_routes(self.code, dict(self.props, _GlitchGain=value), self.sounds)

    def test_episode_and_filter_policy_are_derived_from_controllers(self):
        from unity_defect import room_rules
        code = """
        if (profile.NextEpisodeNumber==4f) { return DefectType.AlwaysNoise; }
        if (profile.NextEpisodeNumber==5f) { return DefectType.ConnectionLost; }
        void UseAlwaysNoise() {
            _service.AdjustAllUnstable.Play(.3f, 0f);
            _service.MonochromeNoise.Play(.2f, 0f);
            _noiseController.ActivateGamePlayingDefectAlwaysNoise();
            UseDefectAudioEffect();
        }
        void UseConnectionLost() {
            _service.GlitchNoImageDirection.PlayGlitch();
            UseDefectAudioEffect();
        }
        void UseDefectAudioEffect() {
            groups.SEGroup.audioMixer.SetFloat("SELowpassFreq", 1200f);
            groups.AmbientBGMGroup.audioMixer.SetFloat("AmbientBGMLowpassFreq", 2000f);
            groups.AmbientSEGroup.audioMixer.SetFloat("AmbientSELowpassFreq", 3000f);
        }
        """
        manager = """
        if (_directionService.GamePlayingDefect.IsConnectionLost()){
            _mainState.Value=MainState.EndGameStartDirection;
        }
        case MainState.Idle:
        if (_directionService.GamePlayingDefect.IsConnectionLost()&&profile.IsPossibleTalkNextMainEpisode()) {
            _storyController.StartStory(ScenarioType.MainScenario, profile.NextEpisodeNumber);
        }
        """
        plan = room_rules(code, manager, 5)
        self.assertEqual((plan["warning"], plan["lost"]), (4, 5))
        self.assertEqual(plan["filters"], dict(system=1200, ambient=2000, interaction=3000))
        self.assertEqual((plan["unstable"], plan["opacity"]), (.3, .2))
        for defect, game, gate in ((code, manager, 4), (code, manager.replace("Idle", "Play"), 5),
                                   (code.replace(".3f", "1.1f"), manager, 5),
                                   (code.replace("3000f", "50000f"), manager, 5)):
            with self.assertRaises(ValueError):
                room_rules(defect, game, gate)

    def test_tutorial_uses_authored_order_playlist_and_fade(self):
        from unity_defect import tutorial_entry
        code = """
        else if (db.IsFirstLogin || db.IsNeedTutorial) {
            _mainState.Value = MainState.EndGameStartDirection;
        }
        case MainState.EndGameStartDirection:
        if (db.IsNeedTutorial) {
            _mainState.Value = MainState.Tutorial1;
            var next = _musicService.CurrentPlayList.FirstOrDefault((Entry x) => x.Title == "First day");
            _musicService.SetRepeat(isrepeat: true);
            player.ChangeVolumeRate(0f);
            player.FadeFromCurrentVolume(next.AudioClip.name,1.2f,1f);
        }
        case MainState.Tutorial1:
        ScenarioType scenarioType = ScenarioType.Intro;
        var book = books.FirstOrDefault((Book x) => x.Scenario==scenarioType && x.EpisodeNumber==3f);
        _scenarioReader.StartReady(scenarioType, book.ID, ScenarioReader.ScenarioReadMode.Auto, isTalkLog:false,
                                   isUseMask:false);
        case MainState.Tutorial6:
        _musicService.SetRepeat(isrepeat: false);
        """
        books = [dict(id="start", type="Intro", episode=3)]
        tracks = [dict(title="Other"), dict(title="First day")]
        self.assertEqual(tutorial_entry(code, books, tracks),
                         dict(chapter="start", track=2, fadeMs=1200))
        for source, playlist in ((code, tracks[:1]), (code, tracks+tracks),
                                 (code.replace("1.2f", "20f"), tracks),
                                 (code.replace("Auto", "Manual"), tracks)):
            with self.assertRaises(ValueError):
                tutorial_entry(source, books, playlist)
