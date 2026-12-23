import unittest

from tools.npr_room.feature_matrix import attach_window_references, settings, story_rows, unlock_rows, window_rows


WINDOW_NAMES = ("Fireworks DeepSea Books WindBell Sakura Snow LightRain HeavyRain ThunderRain Jet Balloon "
                 "Day Sunset Night Cloudy Whale HotSpring Space Locomotive BlueButterfly City Jellyfish "
                 "ValentineSweets Aurora Tulip FerrisWheel FreshGreenery SpaceB Horizon").split()


class FeatureMatrixTests(unittest.TestCase):
    def test_environment_menu_requires_real_source_ids_prices_and_eligibility(self):
        import json
        from pathlib import Path
        from copy import deepcopy
        from tools.npr_room.feature_matrix import ENVIRONMENT_RUN, attach_environment_run, player_coverage
        raw = (Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room" / ENVIRONMENT_RUN).read_bytes()
        proof = json.loads(raw)
        identities = {"unlock-catalog": proof["unlockSHA256"], "window-scenes": proof["windowScenesSHA256"]}
        hashes = {"AmbientSoundType.cs": proof["ambientEnumSHA256"],
                  "OneTimePointGrantService.cs": proof["grantSourceSHA256"]}
        sounds = {row["id"]: row["name"] for row in proof["loops"]}
        sounds.update({5: "Fireworks_First", 6: "Fireworks_Second"})
        windows = {row["name"]: {"source": {"windowViewType": row["id"]}, "evidence": []}
                   for row in proof["views"]}
        env = {row["name"]: {"preconditions": {"policy": "always"}, "evidence": []}
               for row in proof["views"] + proof["loops"]}
        for row in proof["purchases"]:
            env[row["name"]]["preconditions"] = {"policy": "purchase", "cost": row["cost"]}
        wrong_price, locked = deepcopy(env), deepcopy(env)
        wrong_price["Aurora"]["preconditions"]["cost"] += 1
        locked["Brook"]["preconditions"] = {"policy": "scenario", "scenario": "unknown"}
        for items, mapping, data, locks in ((env, {**sounds, 0: "Other"}, raw, identities),
                                             (env, sounds, raw + b" ", identities),
                                             (env, sounds, raw, {**identities, "unlock-catalog": ""}),
                                             (wrong_price, sounds, raw, identities), (locked, sounds, raw, identities)):
            with self.assertRaises(ValueError):
                attach_environment_run(items, windows, mapping, data, locks, hashes)
            self.assertFalse(any(x["evidence"] for x in [*items.values(), *windows.values()]))
        for _ in range(2):
            attach_environment_run(env, windows, sounds, raw, identities, hashes)
        self.assertEqual(len(env["City"]["evidence"]), 2)
        self.assertEqual(len(env["Fireworks"]["evidence"]), 1)
        self.assertEqual(windows["Aurora"]["evidence"][0]["cost"], 14000)
        self.assertEqual(player_coverage({"environment": env})["environment"]["withPlayerEvidence"], 46)

    def test_paid_episodes_require_all_voices_and_correct_purchases(self):
        from copy import deepcopy
        from pathlib import Path
        import json
        from tools.npr_room.feature_matrix import EXTRA_RUN, attach_extra_readings, player_coverage
        raw = (Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room" / EXTRA_RUN).read_bytes()
        proof = json.loads(raw)
        sha = proof["sourceInventorySHA256"]
        story, commands = {}, {}
        for item in proof["observed"]:
            gate = {"ContentType": "PurchaseEnvironment", "arguments": [item["purchase"]]}
            rows = item["commandRows"]
            story[item["group"]] = {"source": {"category": "ExtraScenario", "commandRows": rows},
                                    "preconditions": gate, "evidence": []}
            voices = {v["row"] for v in item["voices"]}
            commands.update({i: {"Command": "0" if i in voices else "1", "ScenarioGroupID": item["group"]}
                             for i in rows})
        invalid = deepcopy(story)
        invalid["extra_03"]["preconditions"]["arguments"] = ["City"]
        altered = deepcopy(commands)
        altered[1200]["Command"] = "5"
        for data, body, identity, source in ((invalid, raw, sha, commands), (story, raw, sha, altered),
                                              (story, raw, "bad", commands), (story, raw + b" ", sha, commands)):
            before = deepcopy(data)
            with self.assertRaises(ValueError):
                attach_extra_readings(data, body, identity, source)
            self.assertEqual(data, before)
        for body in (raw, raw.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")):
            attach_extra_readings(story, body, sha, commands)
        self.assertEqual(sum(len(v["evidence"]) for v in story.values()), 3)
        self.assertEqual(sum(len(v["evidence"][0]["voiceRows"]) for v in story.values()), 36)
        self.assertEqual(player_coverage({"story": story})["story"]["withPlayerEvidence"], 3)

    def test_conversations_require_the_source_trigger_and_a_complete_reading(self):
        from copy import deepcopy
        from pathlib import Path
        import json
        from tools.npr_room.feature_matrix import CONVERSATION_RUN, attach_conversation_readings, player_coverage
        raw = (Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room" / CONVERSATION_RUN).read_bytes()
        proof = json.loads(raw)
        sha = proof["sourceInventorySHA256"]
        story, commands = {}, {}
        for item in proof["observed"]:
            cat = item["group"] == "smalltalk_03"
            gate = {"UnlockStoryEpisode": "main_09" if cat else "main_16",
                    "ContentType": "SmallTalk_CatHeadphone" if cat else "None",
                    "PlayTiming": "GameStartAndBreak" if cat else "Break"}
            rows = item["commandRows"]
            story[item["group"]] = {"source": {"category": "SmallTalk", "commandRows": rows},
                                    "preconditions": gate, "evidence": []}
            voices = {v["row"] for v in item["voices"]}
            commands.update({i: {"Command": "0" if i in voices else "1", "ScenarioGroupID": item["group"]}
                             for i in rows})
        invalid = deepcopy(story)
        invalid["smalltalk_02"]["preconditions"]["PlayTiming"] = "GameStart"
        altered = deepcopy(commands)
        altered[1218]["Command"] = "5"
        for data, body, identity, source in ((invalid, raw, sha, commands), (story, raw, sha, altered),
                                              (story, raw, "bad", commands), (story, raw + b" ", sha, commands)):
            before = deepcopy(data)
            with self.assertRaises(ValueError):
                attach_conversation_readings(data, body, identity, source)
            self.assertEqual(data, before)
        for body in (raw, raw.replace(b"\r\n", b"\n").replace(b"\n", b"\r\n")):
            attach_conversation_readings(story, body, sha, commands)
        self.assertEqual(sum(len(v["evidence"]) for v in story.values()), 2)
        self.assertEqual(sum(len(v["evidence"][0]["voiceRows"]) for v in story.values()), 12)
        self.assertEqual(player_coverage({"story": story})["story"]["withPlayerEvidence"], 2)

    def test_openings_require_original_rows_and_do_not_double_count_the_loop(self):
        from copy import deepcopy
        from pathlib import Path
        import json
        from tools.npr_room.feature_matrix import CHAPTER_RUN, attach_chapter_entries, player_coverage
        raw = (Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room" / CHAPTER_RUN).read_bytes()
        proof = json.loads(raw)
        sha = proof["sourceInventorySHA256"]
        rows = {item["group"]: {"source": {"category": "MainScenario", "episode": str(item["episode"]),
                                             "commandRows": [v["row"] for v in item["voices"]]},
                                 "evidence": []} for item in proof["observed"]}
        rows["main_32"]["evidence"].append({"level": "player-partial"})
        invalid = deepcopy(rows)
        invalid["later_03"]["source"]["commandRows"] = []
        for items, body, identity in ((rows, raw, "bad"), (rows, raw + b" ", sha), (invalid, raw, sha)):
            before = deepcopy(items)
            with self.assertRaises(ValueError):
                attach_chapter_entries(items, body, identity)
            self.assertEqual(items, before)
        for _ in range(2):
            attach_chapter_entries(rows, raw, sha)
        self.assertEqual(len(rows["main_32"]["evidence"]), 2)
        self.assertEqual(player_coverage({"story": rows})["story"]["withPlayerEvidence"], 24)
        self.assertIn(998, rows["main_32"]["evidence"][-1]["voiceRows"])
        self.assertIn("skip", rows["later_01"]["evidence"][0]["scope"])

    def test_window_run_binds_all_numbered_views_and_keeps_the_evidence_scope(self):
        from pathlib import Path
        from tools.npr_room.feature_matrix import WINDOW_RUN, attach_window_run, player_coverage
        names = WINDOW_NAMES
        rows = {name: {"source": {"windowViewType": i}, "evidence": [{"level": "source-isolated"}]}
                for i, name in enumerate(names)}
        root = Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room"
        raw = (root / WINDOW_RUN).read_bytes()
        scene = "0b3f980b6c9a4d200eea6788c11e8e4d4c734b5c32154e4f7d64ccbf45a38aaa"
        attach_window_run(rows, raw, scene)
        self.assertEqual(player_coverage({"window": rows})["window"]["withPlayerEvidence"], 29)
        for index, name in enumerate(names):
            current = rows[name]["evidence"]
            self.assertEqual([row["level"] for row in current], ["source-isolated", "player-partial"])
            self.assertEqual(current[1]["record"], WINDOW_RUN)
            self.assertEqual(current[1]["selection"], f"reference-window-{index}")
            self.assertEqual(current[1]["basis"], "batch")
            self.assertEqual(current[1]["run"], "20261205-014307-room330-all-window-catalogue-0a09b3")

    def test_window_run_rejects_wrong_source_or_reordered_views_without_partial_credit(self):
        import copy
        from pathlib import Path
        from tools.npr_room.feature_matrix import WINDOW_RUN, attach_window_run
        root = Path(__file__).resolve().parents[2] / "docs/acceptance/npr-room"
        raw = (root / WINDOW_RUN).read_bytes()
        scene = "0b3f980b6c9a4d200eea6788c11e8e4d4c734b5c32154e4f7d64ccbf45a38aaa"
        names = WINDOW_NAMES

        def cases(order):
            return {name: {"source": {"windowViewType": i}, "evidence": []} for i, name in enumerate(order)}

        duplicate = cases(names)
        duplicate["Jet"]["source"]["windowViewType"] = 10
        boolean = cases(names)
        boolean["DeepSea"]["source"]["windowViewType"] = True
        for rows, receipt, catalog in [
                (cases(names), raw, "a" * 64),
                (cases(names), raw.replace(b'"screenCaptures":29', b'"screenCaptures":28'), scene),
                (cases(names), raw.replace(b'"nativeDrawnCases":29', b'"nativeDrawnCases":28'), scene),
                (cases(names), raw + b" ", scene), (cases(names[:-1]), raw, scene),
                (cases(names[::-1]), raw, scene), (duplicate, raw, scene), (boolean, raw, scene)]:
            before = copy.deepcopy(rows)
            with self.assertRaises(ValueError):
                attach_window_run(rows, receipt, catalog)
            self.assertEqual(rows, before)

    def test_player_coverage_counts_each_catalog_id_once(self):
        from tools.npr_room.feature_matrix import player_coverage
        rows = {"window": {"City": {"evidence": [{"level": "source-isolated"}, {"level": "player-partial"},
                                                 {"level": "player-partial"}]},
                           "Other": {"evidence": [{"level": "source-isolated"}]}}}
        self.assertEqual(player_coverage(rows), {"window": {"catalog": 2, "withPlayerEvidence": 1,
                                                           "withoutPlayerEvidence": 1}})

    def test_click_coverage_uses_the_observed_source_row_once(self):
        from tools.npr_room.feature_matrix import attach_click_replay
        group = "clickheroine_rest_noon_001"
        story = {group: {"source": {"commandRows": [17]}, "evidence": []}}
        observed = {"group": group, "row": 17, "audioGuid": "1" * 32}
        receipt = {"sourceInventorySHA256": "abc", "observed": [{"groups": [observed, observed]}]}
        attach_click_replay(story, receipt, "abc", "receipt.json")
        self.assertEqual(len(story[group]["evidence"]), 1)
        observed["row"] = 18
        with self.assertRaisesRegex(ValueError, "row"):
            attach_click_replay(story, receipt, "abc", "receipt.json")
        with self.assertRaisesRegex(ValueError, "inventory"):
            attach_click_replay(story, receipt, "different", "receipt.json")

    def test_choice_evidence_requires_the_observed_branch_target(self):
        from tools.npr_room.feature_matrix import attach_choice_replay
        story = {"group": {"source": {"commandRows": [10, 11, 12, 13],
                                       "branches": [{"row": 11, "targets": [{"row": 12}]}]}, "evidence": []}}
        option = {"option": 1, "responseRow": 12, "endRow": 13}
        proof = {"sourceInventorySHA256": "inventory",
                 "observed": [{"group": "group", "row": 10, "branches": [option]}]}
        attach_choice_replay(story, proof, "inventory", "proof.json")
        self.assertEqual(story["group"]["evidence"][0]["record"], "proof.json")
        option["responseRow"] = 10
        with self.assertRaisesRegex(ValueError, "branch"):
            attach_choice_replay(story, proof, "inventory", "proof.json")

    def test_source_rows_preserve_repeated_command_labels_and_unassigned_rows(self):
        groups = [{"ID": "tutorial_01", "Scenario": "18", "EpisodeNumber": "1", "UnlockLevel": "0",
                   "UnlockStoryEpisode": "None", "ContentType": "None", "PlayTiming": "None",
                   "Arg1": "0", "Arg2": "0", "Arg3": "0"}]
        commands = [{"ScenarioGroupID": "tutorial_01", "ID": "intro"},
                    {"ScenarioGroupID": "tutorial_01", "ID": "intro"},
                    {"ScenarioGroupID": "orphan", "ID": "missing"}]
        inventory = {"groups": groups, "commands": commands, "commandsByGroup": {"tutorial_01": [0, 1]},
                     "commandsWithoutGroup": {"orphan": [2]}}
        rows, unassigned = story_rows(inventory, {"branches": []}, {18: "Tutorial"})
        self.assertEqual(rows["tutorial_01"]["source"]["commandRows"], [0, 1])
        self.assertEqual(unassigned, [2])
        inventory["commandsByGroup"]["tutorial_01"] = [0, 0]
        with self.assertRaisesRegex(ValueError, "command row"):
            story_rows(inventory, {"branches": []}, {18: "Tutorial"})

    def test_window_rows_require_one_scene_branch_per_enum_value(self):
        rows = window_rows({"cases": {"20": {"name": "City", "gameObject": 19}}}, {20: "City"})
        self.assertEqual(rows["City"]["source"]["windowViewType"], 20)
        with self.assertRaisesRegex(ValueError, "window enum"):
            window_rows({"cases": {}}, {20: "City"})
        capture = {"case": "City", "sha256": "a" * 64}
        images = {"isolated": {"cases": {"20": capture}}}
        attach_window_references(rows, images)
        self.assertEqual(rows["City"]["evidence"][0]["sha256"], capture["sha256"])
        capture["case"] = "Whale"
        with self.assertRaisesRegex(ValueError, "name disagrees"):
            attach_window_references(rows, images)

    def test_unlocks_keep_price_expiry_and_matching_visual_branch(self):
        catalog = {"environment": {"Aurora": {"policy": "purchase", "cost": 14000, "expires": "20261231235959"}},
                   "decoration": {"Hat": {"policy": "scenario", "scenario": "main_20"}}}
        rows = unlock_rows(catalog, {"main_20"}, {"Aurora"})
        self.assertEqual(rows["environment"]["Aurora"]["preconditions"]["cost"], 14000)
        self.assertEqual(rows["environment"]["Aurora"]["source"]["windowCase"], "Aurora")
        self.assertIsNone(rows["decoration"]["Hat"]["source"]["windowCase"])
        with self.assertRaisesRegex(ValueError, "unknown story group"):
            unlock_rows(catalog, set(), {"Aurora"})

    def test_settings_keep_public_choices_and_exclude_transition_bookkeeping(self):
        source = """
        public class SettingData {
            public ReactiveProperty<GameLanguageType> GameLanguage = new ReactiveProperty<GameLanguageType>();
            public float AmbientBGMVolumeBeforeStory;
            public bool EnablePictureInPicture = true;
            public VolumeInfo GetVolumeInfo(AudioMixerType audioMixerType)
        """
        self.assertEqual(set(settings(source)), {"GameLanguage", "EnablePictureInPicture"})
