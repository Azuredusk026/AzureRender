"""Bind source scene loading calls, scene identities and time gates without running managed code."""
from copy import deepcopy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class LaunchPlan(unittest.TestCase):
    def setUp(self):
        self.scenes = [dict(name=k, buildIndex=i, source=f"Assets/{k}.unity", guid=f"{i+1:032x}") for i, k
                       in enumerate(("Start", "Data", "Menu", "World", "Bridge"))]
        self.sources = {
            "start": """
                // await SceneLoader.LoadSceneAdditiveAsync("Unused");
                var msg = "a string with SceneLoader.LoadSceneAdditiveAsync(\\"Unused\\")";
                await SceneLoader.LoadSceneAdditiveAsync("Data");
                await SceneLoader.LoadSceneAdditiveAsync("Menu");""",
            "entry": """
                SceneLoadHandle handle = SceneLoader.LoadSceneAsync("World", autoActivate : false);
                await UniTask.WaitUntil(() => handle.IsReady);
                float pending = Mathf.Max(0f, 3.25f - elapsed);
                await UniTask.Delay(TimeSpan.FromSeconds(pending));
                loader.FinishDirection(type, true);
                await UniTask.Delay(TimeSpan.FromSeconds(0.625));
                await UniTask.WaitUntil(() => loader.IsFinishDirection(type));
                handle.Activate();""",
            "handle": """
                /* await SceneManager.LoadSceneAsync("Unused"); */
                await SceneManager.LoadSceneAsync("Bridge");
                await UniTask.NextFrame();
                operation = SceneManager.LoadSceneAsync(sceneName);
                operation.allowSceneActivation = autoActivate;"""}

    def route(self):
        from unity_launch import itinerary
        return itinerary(self.scenes, self.sources, "Assets/World.unity")

    def test_target_is_requested_before_overlay_and_activated_after_completion(self):
        route = self.route()
        self.assertEqual(route["request"], ["Start", "Data", "Menu", "World", "Bridge"])
        self.assertEqual(route["activation"], ["Start", "Data", "Menu", "Bridge", "World"])
        self.assertEqual(route["minimumSeconds"], 3.25)
        self.assertEqual(route["finishSeconds"], .625)
        self.assertEqual([v["stage"] for v in route["levels"]], ["boot", "assets", "entry", "transition", "content"])
        self.assertEqual(route["levels"][3]["guid"], self.scenes[4]["guid"])
        self.scenes[1], self.scenes[3] = self.scenes[3], self.scenes[1]
        self.assertEqual(route, self.route())

    def test_disallows_guesses_about_order_duplicate_names_unknown_calls_and_missing_gates(self):
        original = deepcopy(self.scenes)
        for key, bad in (("name", "Start"), ("guid", self.scenes[4]["guid"]), ("buildIndex", 3)):
            self.scenes[1][key] = bad
            with self.assertRaises(ValueError):
                self.route()
            self.scenes = deepcopy(original)
        src = deepcopy(self.sources)
        for k, before, after in (("start", '"Menu"', 'nextName'), ("start", '"Data"', '"Scene"'),
                                 ("handle", '"Bridge"', '"World"'), ("entry", "3.25f", "-9f"),
                                 ("entry", "handle.Activate()", "other.Activate()"),
                                 ("entry", "IsReady", "Ready"), ("entry", "0.625", "1000000"),
                                 ("entry", "false", "true"), ("entry", "IsFinishDirection", "IsReady")):
            self.sources[k] = src[k].replace(before, after)
            with self.subTest(k=k, field=before), self.assertRaises(ValueError):
                self.route()
            self.sources = deepcopy(src)

    def test_special_finish_is_selected_from_the_source_episode_condition(self):
        from unity_launch import special_finish
        src = 'if (save.Data.NextChapter == 3f) { mode = Animation.Damaged; }'
        rows = [dict(type="Plot", id=key, episode=i + 1) for i, key in enumerate("abc")]
        gate = dict(field="NextChapter", value="Damaged", category="Plot")
        self.assertEqual(special_finish(src, gate, rows[::-1]), {"next": 3, "ids": list("abc")})
        for program, catalog in ((src, rows[1:]), (src + src, rows), (src.replace("3f", "3.5f"), rows)):
            with self.assertRaises(ValueError):
                special_finish(program, gate, catalog)
