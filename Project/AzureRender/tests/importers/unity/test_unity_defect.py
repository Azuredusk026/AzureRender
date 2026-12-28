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
