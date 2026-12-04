"""Check the chapter data consumed by the room story reader."""

import unittest

from tools.npr_room.build_voice_room import LANGUAGES
from tools.npr_room.story_chapters import compile_chapters


class StoryChaptersTests(unittest.TestCase):
    def setUp(self):
        self.guid = "cae707ef2f774541a7eae7454f9cbdf4"
        self.checksum = "1" * 64
        self.media = {self.guid: {"source": "Assets/voice.ogg", "sha256": self.checksum}}
        self.native = {self.checksum + ".ogg": {"frames": 96000, "sampleRate": 48000}}

        def row(key, value, localization="0", arg1="0", arg2="0", arg3="0"):
            return {"ID": key, "ScenarioGroupID": "tutorial", "Command": str(value), "Arg1": arg1,
                    "Arg2": arg2, "Arg3": arg3, "Arg4": "0", "LocalizationID": localization,
                    "BodyMotion": "12", "FacialMotion": "15", "Talker": "1", "LookScale": "0.4",
                    "LookSpeedSeconds": "0.8", "LookEaseType": "0"}

        def text(key, voice):
            return {"ID": key, "Voice": voice, **{field: key + "-" + field for field in LANGUAGES}}

        self.story = {"groups": [{"ID": "tutorial", "Scenario": "18", "EpisodeNumber": "1", "UnlockLevel": "0",
                                  "TitleLocalizationID": "title", "SubtitleLocalizationID": "subtitle"}],
                      "commands": [row("duplicate", 100, arg1="1.5"), row("duplicate", 215, arg1=".05", arg2=".1"),
                                   row("options", 15, "option", "reply", "1"),
                                   row("reply", 0, "line", "1.5", "1.25"), row("end", 12)],
                      "commandsByGroup": {"tutorial": [0, 1, 2, 3, 4]},
                      "localization": [text(key, "voice" if key == "line" else "")
                                       for key in ("title", "subtitle", "option", "line")]}
        self.names = {0: "Text", 12: "EndScenario", 15: "TutorialSelection", 100: "SetDirectionDelaySeconds",
                      215: "DirectionMonochromeNoise"}

    def compile(self):
        return compile_chapters(self.story, self.names, self.media, self.native, ["tutorial"])

    def test_source_row_ids_and_typed_voice_timings(self):
        chapters, assets = self.compile()
        chapter, = chapters
        self.assertEqual(chapter["group"], "tutorial")
        self.assertEqual(chapter["category"], 18)
        self.assertEqual(chapter["unlockLevel"], 0)
        self.assertEqual(chapter["title"]["Ko"], "title-Ko")
        delay, noise, option, reply, end = chapter["commands"]
        self.assertEqual((delay["row"], noise["row"]), (0, 1))
        self.assertEqual(noise["command"], "DirectionMonochromeNoise")
        self.assertEqual(noise["arguments"], [".05", ".1", "0", "0"])
        self.assertEqual((option["target"], option["usedKey"], option["translations"]["Ja"]), (4, 1, "option-Ja"))
        self.assertEqual((reply["delay"], reply["hold"], reply["frames"], reply["sampleRate"]), (1.5, 1.25, 96000, 48000))
        self.assertEqual((reply["bodyMotion"], reply["faceMotion"], reply["look"]),
                         (12, 15, {"scale": .4, "seconds": .8, "ease": 0}))
        self.assertEqual(reply["audioGuid"], self.guid)
        self.assertEqual(assets[0]["sha256"], self.checksum)
        self.assertEqual(end["command"], "EndScenario")

    def test_loop_uses_group_local_selection_and_original_voiced_lines(self):
        commands = self.story["commands"]
        commands[0].update(Command="80", LocalizationID="line", Arg1="0", Arg2="0")
        commands[1].update(Command="81", Arg1="3", Arg2="5", Arg3="options", Arg4="0.3")
        commands[2]["Command"] = "3"
        self.names.update({80: "AddTextLoop", 81: "StartTextLoop", 3: "Selection"})
        chapters, _ = self.compile()
        line, loop = chapters[0]["commands"][:2]
        self.assertEqual((line["audioGuid"], line["translations"]["En"]), (self.guid, "line-En"))
        self.assertEqual((loop["optionStart"], loop["minDelay"], loop["maxDelay"], loop["choiceDelay"]),
                         (3, 3, 5, .3))
        commands[1]["Arg3"] = "reply"
        with self.assertRaisesRegex(ValueError, "Selection"):
            self.compile()

    def test_branch_target_must_stay_in_the_group(self):
        self.story["commands"][2]["Arg1"] = "missing"
        with self.assertRaisesRegex(ValueError, "target"):
            self.compile()

    def test_ending_commands_preserve_timing_track_and_gain(self):
        commands = self.story["commands"]
        commands[0].update(Command="90", Arg1="2.5", Arg3="0")
        commands[1]["Command"] = "91"
        commands[2].update(Command="40", Arg1="Closing theme", Arg2="0", Arg3="2")
        commands[3]["Command"] = "92"
        self.names.update({90: "BlackFadeOut", 91: "StartEndCredits",
                           40: "ChangeVolumeBGM", 92: "FinishEndCredits"})

        chapters, _ = self.compile()
        curtain, credits, music, return_to_room, end = chapters[0]["commands"]
        self.assertEqual((curtain["command"], curtain["seconds"]), ("BlackFadeOut", 2.5))
        self.assertEqual(credits["command"], "StartEndCredits")
        self.assertEqual((music["track"], music["gain"], music["seconds"]), ("Closing theme", 0, 2))
        self.assertEqual((return_to_room["command"], end["command"]), ("FinishEndCredits", "EndScenario"))
        commands[2]["Arg3"] = "-1"
        with self.assertRaises(ValueError):
            self.compile()

    def test_camera_stop_is_an_optional_timed_frame_hold(self):
        command = self.story["commands"][0]
        command.update(Command="300", Arg2="1.4")
        self.names[300] = "CameraStop_1"
        for authored, expected in (("1.4", 1.4), ("0", 0), ("-1", -1)):
            command["Arg2"] = authored
            chapters, _ = self.compile()
            self.assertEqual(chapters[0]["commands"][0]["holdSeconds"], expected)
        for invalid in ("-2", "nan", "inf"):
            command["Arg2"] = invalid
            with self.assertRaises(ValueError):
                self.compile()

    def test_text_can_have_an_empty_source_voice(self):
        self.story["localization"][-1]["Voice"] = ""
        chapters, assets = self.compile()
        self.assertEqual(assets, [])
        self.assertEqual(chapters[0]["commands"][3]["translations"]["ZhHans"], "line-ZhHans")
        self.assertNotIn("asset", chapters[0]["commands"][3])


if __name__ == "__main__":
    unittest.main()
