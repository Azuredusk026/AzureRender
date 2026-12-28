"""Exercise a scene package without including protected source artwork or chapter text."""
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_source import write_json


def read(path):
    return json.loads(path.read_bytes())


class LaunchPackage(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.package = root = Path(temp.name)
        assets = self.assets = root / "assets"
        assets.mkdir()
        self.plan = {"minimumSeconds": 2, "finishSeconds": .5,
                     "levels": [dict(stage=s, name=s.title(), asset=f"assets:/flow-{i}.azurelevel",
                                    source=f"Assets/{s}.unity", buildIndex=i, guid=f"{i+1:032x}") for i, s in
                                enumerate(("boot", "assets", "entry", "transition", "content"))]}
        statuses = ("loop", "finish", "error", "reveal", "errorReveal", "exit")
        self.splash = ({"states": {k: {"duration": .5, "frames": 2} for k in statuses}},
                       '<div id="sprite"></div>', ["#sprite{width:1px}"], {k: ["/*"+k+"*/"] for k in statuses})
        self.canvas = {"rml": "assets:/native.rml", "table": "assets:/native.azluadata",
                       "librarySet": "assets:/native.azlualibs", "script": "assets:/native.lua"}
        self.master = {k: [1] for k in ("chapters", "languages", "loops", "environments", "skins", "slots")}
        self.master.update(text={"oops": {"de": "Fehler"}}, economy={"rate": 3})
        self.options = {"launchFlow": {"messages": {"accept": "oops", "exit": "oops", "problem": "oops"}},
                        "master": self.master, "masterCatalog": {"table": "assets:/sample.azluadata"}}
        view = {"account": {"slot": "game"}, "preferences": {"fields": [{"id": "lang", "change": "locale",
                                                                                 "initial": "de"}]}}
        write_json(assets / "native.azluadata", {"schemaVersion": 1, "value": view})
        write_json(assets / "native.azlualibs", {"schemaVersion": 2, "libraries": ["assets:/kit.lua"], "tables": []})
        (assets / "native.rml").write_text("<rml><head></head><body>main</body></rml>", encoding="utf8")
        room = {"nodes": [{"id": "other"}, {"id": "screen", "components": {
            "azure.game-ui": {"data": {"asset": self.canvas["rml"]}},
            "azure.script": {"data": {"asset": self.canvas["script"], "librarySet": self.canvas["librarySet"]}}}}],
                "resources": [{"id": "target"}], "sceneType": "sample", "id": "room"}
        write_json(assets / "resident.azurelevel", room)
        write_json(root / "project.azureproject", {"id": "client", "startupScene": "assets:/resident.azurelevel",
                                                   "runtime": {"schemaVersion": 1, "input": {"test": []}}})

    def publish(self):
        from unity_entry import emit
        return emit(self.package, self.plan, self.splash, self.options, self.canvas)

    def test_shared_assets_separate_entry_saves_and_repeatable_refresh(self):
        resident = self.assets / "resident.azurelevel"
        direct = resident.read_bytes()
        for _ in range(2):
            self.publish()
            entry = read(self.package / "entry.azureproject")
            self.assertEqual(entry["id"], "client")
            self.assertEqual(entry["startupScene"], "assets:/flow-0.azurelevel")
            self.assertIn("ui.click:flow-retry", entry["runtime"]["input"])
            self.assertEqual(read(self.package / "project.azureproject")["runtime"]["input"], {"test": []})
            self.assertEqual(direct, resident.read_bytes())
            self.assertEqual(len(list(self.assets.glob("flow-*.azurelevel"))), 5)
            for i in range(5):
                level = read(self.assets / f"flow-{i}.azurelevel")
                self.assertTrue(level["unitySceneFlow"])
                row = self.plan["levels"][i]
                # AssetDatabase discovers every nested "asset" field as a dependency.
                self.assertNotIn("asset", level["unitySource"])
                self.assertEqual(level["unitySource"]["guid"], row["guid"])
                self.assertEqual(level["unitySource"]["buildIndex"], i)
                self.assertEqual(row["asset"], f"assets:/flow-{i}.azurelevel")
                self.assertNotIn(f'"asset": "{row["asset"]}"', json.dumps(level))
                mount = level["nodes"][-1]["components"]
                libraries = read(self.assets / mount["azure.script"]["data"]["librarySet"].split(":/")[1])
                self.assertEqual(libraries["libraries"].count("assets:/runtime-scene-flow.lua"), 1)
                flow = next(x for x in libraries["tables"] if x["name"] == "flow")
                data = read(self.assets / flow["asset"].split(":/")[1])["value"]
                self.assertEqual(data["slot"], "game")
                if i < 4:
                    self.assertEqual(data["target"], f"assets:/flow-{i+1}.azurelevel")
                    self.assertEqual(level["resources"], [])
                else:
                    self.assertEqual(level["resources"], [{"id": "target"}])
                    text = (self.assets / mount["azure.game-ui"]["data"]["asset"].split(":/")[1]).read_text("utf8")
                    self.assertIn("main", text)
                    self.assertIn("reveal-0", text)
                    self.assertNotIn("flow-help", text)

    def test_never_overwrites_non_generated_scenes(self):
        other = self.assets / "flow-1.azurelevel"
        write_json(other, {"id": "other"})
        with self.assertRaises(ValueError):
            self.publish()
        self.assertEqual(read(other), {"id": "other"})
        self.assertFalse((self.package / "entry.azureproject").exists())

    def test_runtime_manifest_follows_activation_not_build_indices(self):
        from unity_entry import bind_manifest
        scenes = [dict(x, project="assets:/unpublished") for x in self.plan["levels"]]
        scenes[-1], scenes[-2] = scenes[-2], scenes[-1]
        for document, name in (({"scenes": scenes}, "project-data-manifest.json"),
                               ({"value": {"scenes": scenes}}, "project-data.azluadata")):
            write_json(self.assets / name, document)
        output = bind_manifest(self.assets, dict(self.plan,project="entry.azureproject"))
        for content in (output, read(self.assets / "project-data-manifest.json"),
                        read(self.assets / "project-data.azluadata")["value"]):
            self.assertEqual(content["transitions"][-1]["from"], "Transition")
            self.assertEqual(content["transitions"][-1]["to"], "Content")
        self.assertEqual(output["startup"], "Boot")
        row = read(self.assets / "project-data-manifest.json")["scenes"][-1]
        self.assertNotIn("project", row)
        self.assertEqual(row["level"], self.plan["levels"][-2]["asset"])


class LaunchEvidence(unittest.TestCase):
    def test_validation_cannot_end_on_a_splash_revision(self):
        from entry_evidence import verify
        manifest = {"startupScene": "A", "transitions": [{"from": "A", "to": "B"}, {"from": "B", "to": "C"}]}
        steps = [{"op":"wait-until","name":"game.levelRevision","equals":i} for i in (2, 3, 4)]
        steps += [{"op":"query", "name":"game.state"}]
        result = dict(passed=True, completedSteps=4, plannedSteps=4,
                      steps=[dict(step=k, passed=True, value=v) for k, v in
                             enumerate([2, 3, 4, json.dumps({"levelRevision":4, "animations":[1]})])])
        report = dict(scene="C", levelRevision=3, nodes=[1], activeScripts=1, uiDrawCalls=1,
                      scriptErrors=[], presentationErrors=[])
        log = "[ok] Level committed: B\n[ok] Level committed: C\n"
        self.assertEqual(verify(manifest, steps, result, report, log)["committed"], ["A", "B", "C"])
        for bad in (dict(report, scene="B"), dict(report, levelRevision=2), dict(report, activeScripts=0),
                    dict(report, scriptErrors=["failure"]), dict(report, presentationErrors=["failure"])):
            with self.assertRaises(ValueError):
                verify(manifest, steps, result, bad, log)
        with self.assertRaises(ValueError):
            verify(manifest, steps, result, report, log.splitlines()[0])
        with self.assertRaises(ValueError):
            verify(manifest, steps, dict(result, completedSteps=3), report, log)
        with self.assertRaises(ValueError):
            verify(manifest, steps[:-2]+steps[-1:], dict(result, completedSteps=3, plannedSteps=3,
                   steps=result["steps"][:2]+[dict(result["steps"][-1], step=2)]), report, log)
