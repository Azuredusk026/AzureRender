"""Check the chapter data consumed by the room story reader."""

import unittest

from tools.npr_room.build_voice_room import LANGUAGES
from tools.npr_room.story_chapters import (
    compile_chapters, compile_extra_chapters, compile_side_chapter, compile_smalltalk_chapters,
)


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

    def test_extra_episodes_are_not_part_of_main_or_special_order(self):
        def extra():
            return compile_extra_chapters(self.story, self.names, self.media, self.native, ["tutorial"])
        with self.assertRaises(ValueError):
            extra()
        self.story["groups"][0]["Scenario"] = "24"
        with self.assertRaises(ValueError):
            self.compile()
        with self.assertRaises(ValueError):
            compile_side_chapter(self.story, self.names, self.media, self.native, "tutorial", 24)
        chapters, media = extra()
        self.assertEqual((chapters[0]["category"], len(media)), (24, 1))

    def test_smalltalk_requires_an_untitled_group(self):
        def talk():
            return compile_smalltalk_chapters(self.story, self.names, self.media, self.native, ["tutorial"])
        with self.assertRaises(ValueError):
            talk()
        group = self.story["groups"][0]
        group["Scenario"] = "23"
        with self.assertRaises(ValueError):
            talk()
        group["TitleLocalizationID"] = group["SubtitleLocalizationID"] = "0"
        with self.assertRaises(ValueError):
            self.compile()
        chapters, media = talk()
        self.assertEqual((chapters[0]["category"], len(media)), (23, 1))
        self.assertNotIn("title", chapters[0])
        self.assertNotIn("subtitle", chapters[0])

    def test_special_story_is_opt_in_and_category_bound(self):
        self.story["groups"][0]["Scenario"] = "51"
        with self.assertRaises(ValueError):
            self.compile()

        def side(category):
            return compile_side_chapter(self.story, self.names, self.media, self.native, "tutorial", category)

        for invalid in (1, 18, True, None, "51", 51.0, 49, 50, 52, 57):
            with self.subTest(category=invalid), self.assertRaises(ValueError):
                side(invalid)
        result, audio = side(51)
        self.assertEqual(result["category"], 51)
        self.assertEqual([a["guid"] for a in audio], [self.guid])
        self.story["groups"][0]["Scenario"] = "18"
        with self.assertRaises(ValueError):
            side(51)
        self.assertEqual(self.compile()[0][0]["commands"], result["commands"])

    def test_group_instability_validates_its_source_parameters(self):
        self.names[215] = "DirectionAdjustAllUnstable"
        row = self.story["commands"][1]
        for amount, seconds, ease in (("0", "0", "0"), ("1", "4", "isSine"), ("0.5", "1", "")):
            with self.subTest(amount=amount, seconds=seconds, ease=ease):
                row.update(Arg1=amount, Arg2=seconds, Arg3=ease)
                chapters, _ = self.compile()
                self.assertEqual(chapters[0]["commands"][1]["arguments"], [amount, seconds, ease, "0"])
        for amount, seconds, ease in (("-0.1", "1", "0"), ("1.1", "1", "0"),
                                      ("0.5", "", "0"), ("0.5", "nan", "0"),
                                      ("0.5", "1", "unknown")):
            with self.subTest(amount=amount, seconds=seconds, ease=ease):
                row.update(Arg1=amount, Arg2=seconds, Arg3=ease)
                with self.assertRaises(ValueError):
                    self.compile()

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

    def test_scene_cues_compile_original_audio_timing(self):
        commands = self.story["commands"]
        commands[0]["Command"] = "300"
        commands[1].update(Command="301", Arg1="cue", Arg2="0", Arg3=".15", Arg4="2")
        commands[2]["Command"] = "302"
        self.names.update({300: "ScreenSharing_1_Play", 301: "PlaySE", 302: "ScreenSharing_1_End"})
        sound_guid = "eb6dc2b4e76745fc8925790d33e401aa"
        self.media[sound_guid] = {"source": "Assets/Audio/SE/cue.ogg", "sha256": self.checksum}

        chapters, voices = self.compile()
        start, cue, end, *_ = chapters[0]["commands"]
        self.assertEqual((start["command"], end["command"]), ("ScreenSharing_1_Play", "ScreenSharing_1_End"))
        self.assertEqual((cue["sceneSoundGuid"], cue["soundAsset"], cue["frames"], cue["sampleRate"]),
                         (sound_guid, "story-se/eb6dc2b4-e767-45fc-8925-790d33e401aa.ogg", 96000, 48000))
        self.assertEqual((cue["loop"], cue["delaySeconds"], cue["stopSeconds"]), (False, .15, 2))
        self.assertEqual([row["guid"] for row in voices], [self.guid])

        commands[1].update(Arg2="1", Arg4="-1")
        cue = self.compile()[0][0]["commands"][1]
        self.assertEqual((cue["loop"], cue["stopSeconds"]), (True, -1))
        for field, value in (("Arg1", "missing"), ("Arg2", "2"), ("Arg3", "-1"), ("Arg4", "-2")):
            with self.subTest(field=field):
                old = commands[1][field]
                commands[1][field] = value
                with self.assertRaises(ValueError):
                    self.compile()
                commands[1][field] = old

    def test_text_can_have_an_empty_source_voice(self):
        self.story["localization"][-1]["Voice"] = ""
        chapters, assets = self.compile()
        self.assertEqual(assets, [])
        self.assertEqual(chapters[0]["commands"][3]["translations"]["ZhHans"], "line-ZhHans")
        self.assertNotIn("asset", chapters[0]["commands"][3])


if __name__ == "__main__":
    unittest.main()
