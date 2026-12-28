import json
import sys
import tempfile
import unittest
from pathlib import Path

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_source import Project
from unity_master import MasterIndex


class MasterTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.assets = self.root / "Assets"
        self.assets.mkdir()
        self.output = self.root / "export"
        self.output.mkdir()

    def test_join_enum_backed_skins_and_gates_by_identity(self):
        (self.assets / "Kinds.cs").write_text("""
        public enum Slot : byte { Light=7, Alias=Light }
        public enum Form { Lamp = 40 }
        // Do not parse enum Look { Other = 30 }
        public enum Look { Violet = 0x1f, [Flag(Value="x")] Rose }
        """, encoding="utf8")
        bindings = {"slots": "Parts.Slots", "models": "Parts.Models", "skins": "Parts.Colors",
                    "skinAccess": "Prices.Items"}
        spec = {"schemaVersion": 1, "tables": bindings,
                "enums": {k: ["Assets/Kinds.cs", n] for k, n in
                          (("slots", "Slot"), ("models", "Form"), ("skins", "Look"))}}
        parts = {"Slots": [{"CategoryType": "7", "CategoryNameLocalizeID": "ui_lamp"}],
                 "Models": [{"ModelType": "40", "CategoryType": "7"}],
                 "Colors": [{"SkinType": "32", "ModelType": "40", "IsCategoryDefault": "0"},
                            {"SkinType": "31", "ModelType": "40", "IsCategoryDefault": "1"}]}
        prices = {"Items": [{"ItemType": "Violet", "ConditionsType": "None"},
                            {"ItemType": "Rose", "ConditionsType": "PointPurchase", "Arg1": "45"}]}
        data = [{"name": n, "objects": [{"data": x}]} for n, x in (("Parts", parts), ("Prices", prices))]
        catalog = MasterIndex(Project(self.root), data, spec).inventory()
        self.assertEqual(catalog["slots"][0]["key"], "Light")
        self.assertEqual(catalog["models"][0]["key"], "Lamp")
        rose, violet = catalog["skins"]
        self.assertEqual((rose["key"], rose["model"], rose["slot"], rose["access"]["price"]),
                         ("Rose", 40, 7, 45))
        self.assertTrue(violet["default"])
        self.assertEqual(violet["access"]["kind"], "free")
        prices["Items"].pop()
        with self.assertRaisesRegex(ValueError, "Rose"):
            MasterIndex(Project(self.root), data, spec).inventory()

    def test_environment_identity_events_are_not_looped_and_voice_uses_guid(self):
        from unity_audio_catalog import publish_audio
        import wave
        import io

        (self.assets / "IDs.cs").write_text("""
        enum View { Meadow = 13 }
        enum Effect { Bee=40, Night=53, Echo=3 }
        enum Location { Night=15, Meadow=0 }
        """, encoding="utf8")
        spec = {"schemaVersion": 1, "tables": {"environments": "Scene.List", "ambient": "Scene.Sounds",
                                              "environmentAccess": "Scene.Keys"},
                "enums": {"windows": ["Assets/IDs.cs", "View"], "ambient": ["Assets/IDs.cs", "Effect"],
                          "environments": ["Assets/IDs.cs", "Location"]},
                "sequences": {"Meadow": ["Bee", "Echo"]}}
        sounds, audio = [], []
        for i, code in enumerate([3, 40, 53], 1):
            ident = str(i) * 32
            target = self.assets / f"clip{i}.wav"
            with wave.open(str(target), "wb") as f:
                f.setparams((1, 2, 24000, 0, 'NONE', 'not compressed'))
                f.writeframes(bytes([i, 0]) * 120)
            if code == 53:
                original = bytearray(target.read_bytes())
                original[4:8] = original[40:44] = bytes(4)
                target.write_bytes(original)
            target.with_suffix(".wav.meta").write_text("guid: " + ident, encoding="ascii")
            sounds.append({"AmbientSound": str(code), "AudioClip": {"guid": ident}})
            audio.append({"name": target.stem, "guid": ident, "role": "sfx", "source": "Assets/" + target.name})
        project = Project(self.root)
        master = {"Sounds": sounds, "List": [{"EnvironmentType": str(i), "NameLocalizeID": "title"}
                                            for i in (0, 15)],
                  "Keys": [{"ItemType": "Night", "ConditionsType": "Scenario", "Arg1": "intro"},
                           {"ItemType": "Meadow", "ConditionsType": "Scenario", "Arg1": "None"}]}
        index = MasterIndex(project, [{"name": "Scene", "objects": [{"data": master}]}], spec)
        clips = publish_audio(project, audio, self.output)
        self.assertEqual(clips, publish_audio(Project(self.root), audio, self.output, workers=1))
        self.assertEqual(list(clips), [e["guid"] for e in audio])
        with self.assertRaisesRegex(ValueError, "Duplicate audio GUID"):
            publish_audio(project, audio + audio, self.output, workers=3)
        with self.assertRaises(ValueError):
            publish_audio(project, audio, self.output, workers=0)
        self.assertEqual(clips["3"*32]["seconds"], .005)
        corrected = self.output / clips["3"*32]["asset"].split(":/")[1]
        self.assertEqual(corrected.read_bytes()[44:], original[44:])
        self.assertEqual(target.read_bytes(), original)
        self.assertNotEqual(clips["3"*32]["sha256"], clips["3"*32]["sourceSha256"])
        self.assertTrue((self.output / clips["2"*32]["asset"].split(":/")[1]).is_file())
        env = index.environment(clips)
        meadow, night = env["environments"]
        self.assertEqual((meadow["window"], meadow["sequence"]), (13, ["Bee", "Echo"]))
        self.assertEqual((night["loop"], night["access"]["chapter"]), ("Night", "intro"))
        self.assertNotIn("window", night)
        self.assertEqual([row["key"] for row in env["loops"]], ["Night"])
        self.assertEqual(env["loops"][0]["asset"], clips["3"*32]["asset"])
        broken = dict(clips)
        broken.pop("2"*32)
        with self.assertRaisesRegex(ValueError, "AudioClip"):
            index.environment(broken)

    def test_seven_languages_have_source_values_fallback_and_conflict_checks(self):
        from unity_ui_text import localization_table, LocalizedText
        row = {"ID": "ui_a", "Ja": "家", "En": "House", "ZhHans": "房", "ZhHant": "房屋",
               "Pt": "Casa", "Ko": "집", "Ru": "Дом"}
        lookup = localization_table([{"objects": [{"data": {"Rows": [row]}}]}])
        self.assertEqual(set(lookup["ui_a"]), {"en", "zh-Hans", "zh-Hant", "ru", "pt-BR", "ko", "ja"})
        for language, value in [("ja", "家"), ("ko", "집"), ("pt-BR", "Casa"), ("ru", "Дом")]:
            consumer = LocalizedText({"strings": lookup, "locale": language})
            self.assertEqual(consumer.bind("title", "ui_a"), value)
            self.assertEqual(consumer.bind("secondary", {"en": "Retry", "zh-Hans": "重试"}), "Retry")
        with self.assertRaises(ValueError):
            LocalizedText({"locale": "unlisted"})

    def test_branch_references_use_group_and_exact_position_amid_repeated_commands(self):
        from unity_story import compile_story
        (self.assets / "Modes.cs").write_text(
            "enum Mode { Text, Selection, Jump } enum Kind { Welcome }", encoding="ascii")
        spec = {"schemaVersion": 1, "tables": {"chapters": "Story.Groups", "commands": "Story.Lines"},
                "enums": {"commands": ["Assets/Modes.cs", "Mode"], "chapters": ["Assets/Modes.cs", "Kind"]}}
        rows = [{"ScenarioGroupID": group, "ID": name, "Command": str(code), "Arg1": target}
                for group, name, code, target in [("a", "entry", 1, "yes"), ("a", "wait", 0, ""),
                                                  ("a", "wait", 0, ""), ("a", "yes", 0, ""),
                                                  ("b", "yes", 0, ""), ("unknown", "x", 0, "")]]
        data = [{"name": "Story", "objects": [{"data": {"Lines": rows,
                 "Groups": [{"ID": name, "Scenario": "0"} for name in ("a", "b", "empty")]}}]}]
        index = MasterIndex(Project(self.root), data, spec)
        result = compile_story(index, {})
        self.assertEqual([g["id"] for g in result["chapters"]], ["a", "b", "empty"])
        self.assertEqual(result["chapters"][0]["rows"][0]["to"], 4)
        self.assertEqual([r["line"] for r in result["chapters"][0]["rows"]], list(range(4)))
        self.assertEqual(result["unassigned"][0]["line"], 5)
        self.assertEqual(result["chapters"][2]["rows"], [])
        rows[0]["Arg1"] = "wait"
        with self.assertRaisesRegex(ValueError, "Ambiguous"):
            compile_story(index, {})
        rows[0]["Arg1"] = "x"
        with self.assertRaisesRegex(ValueError, "Unknown"):
            compile_story(index, {})

    def test_compact_mount_keeps_voice_identity_and_missing_observable(self):
        from unity_catalog import compile_catalog
        (self.assets / "Preferences.cs").write_text("""
        class Settings { public bool Captions; public int Scratch; public ReactiveProperty<int> Start; }
        """, encoding="utf8")
        spec = {"schemaVersion": 1, "tables": {"strings": "Languages.Items"},
                "settings": [{"source": "Assets/Preferences.cs", "ignore": ["Scratch"]}]}
        data = {"audio": [], "masterData": [{"name": "Languages", "objects": [{"data": {"Items": [
            {"ID": "dialog_1", "En": "Hello", "Ja": "こんにちは", "Voice": "missing"},
            {"ID": "dialog_2", "En": "Goodbye", "Ja": "またね"}]}}]}]}
        result = compile_catalog(Project(self.root), data, spec, self.output)
        runtime = json.loads((self.output / "master-runtime.azluadata").read_bytes())["value"]
        self.assertEqual(runtime["text"]["dialog_1"]["ja"], "こんにちは")
        self.assertNotIn("dialog_1", runtime["voices"])
        self.assertEqual(result["missingVoices"], {"dialog_1": "missing"})
        self.assertEqual([f["name"] for f in runtime["settings"]], ["Captions", "Start"])
        self.assertEqual(result["counts"]["strings"], 2)
        self.assertFalse(any(str(self.root) in f.read_text(encoding="utf8") for f in self.output.glob("*")))
        with self.assertRaisesRegex(ValueError, "schemaVersion"):
            compile_catalog(Project(self.root), data, dict(spec, schemaVersion=2), self.output)
