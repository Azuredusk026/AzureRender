"""Prove the scene graph, sparse presets, stems and marker timeline agree."""
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
import json

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))


class Scenery(unittest.TestCase):
    def setUp(self):
        self.catalog = {"environments": [{"key": "Noon", "window": 10},
                                         {"key": "Dusk", "window": 3},
                                         {"key": "Glass", "window": 0, "loop": "Flute"},
                                         {"key": "Flute"}], "chapters": []}
        self.preset = {"schemaVersion": 1, "selector": "backdrop", "initial": "Noon", "entries": [
            {"name": "Dusk", "sky": {}}, {"name": "Noon", "sky": {}},
            {"name": "Glass", "sky": {}, "activeSubtrees": [["Ways", "Glass Root"]]}]}
        self.spec = {"profile": "windows.json"}
        self.opts = {"master": self.catalog, "residentLighting": ["noon", "dusk"], "scenery": self.spec}

    def test_profile_binds_by_name_and_checks_chapter_targets(self):
        from unity_scenery import profile
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "windows.json"
            f.write_text(json.dumps(self.preset), encoding="utf8")
            spec = profile(self.opts, f.parent)
            self.assertEqual(spec["periods"], {"Noon": "noon", "Dusk": "dusk"})
            self.assertEqual(spec["profile"], self.preset)
            self.assertEqual(len(spec["sha256"]), 64)
            self.catalog["chapters"] = [{"rows": [{"op": "ChangeWindowView", "args": ["Rain"]}]}]
            with self.assertRaisesRegex(ValueError, "Rain"):
                profile(self.opts, f.parent)

    def test_ambiguous_partial_and_external_profiles_rejected(self):
        from unity_scenery import profile
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / "windows.json"
            for entries in (self.preset["entries"][:-1], self.preset["entries"] * 2):
                f.write_text(json.dumps(dict(self.preset, entries=entries)), encoding="utf8")
                with self.assertRaises(ValueError):
                    profile(self.opts, f.parent)
            self.spec["profile"] = "../other.json"
            with self.assertRaises(ValueError):
                profile(self.opts, f.parent)

    def test_scene_bindings_use_serialized_objects_and_exact_roots(self):
        from unity_scenery import roots
        doc = SimpleNamespace(kind="MonoBehaviour",
                              data={"_gLass": {"fileID": "7"}, "_dusk": {"fileID": "20"}, "_noon": {"fileID": "4"}})
        names = {"7": "Glass Root", "20": "dusk", "4": "Noon"}
        compiler = SimpleNamespace(docs={"33": doc}, objects={k: SimpleNamespace(data={"m_Name": name})
                                                            for k, name in names.items()})
        service, rows = roots(compiler, self.preset)
        self.assertEqual(service, "33")
        self.assertEqual(rows["Glass"], "7")
        self.preset["entries"][-1]["activeSubtrees"] = [["Else", "Glass Root 2"]]
        with self.assertRaisesRegex(ValueError, "Glass"):
            roots(compiler, self.preset)
        self.preset["entries"][-1].pop("activeSubtrees")
        compiler.docs["34"] = deepcopy(doc)
        with self.assertRaisesRegex(ValueError, "binding"):
            roots(compiler, self.preset)

    def test_scheduled_sounds_are_chronological_with_authored_duration(self):
        from unity_scenery import schedule
        markers = [{"m_Time": "1.5", "soundType": "1"}, {"m_Time": ".125", "soundType": "0"}]
        result = schedule(markers, ["deep", "sharp"], "soundType", 2.)
        self.assertEqual(result["marks"], [[.125, "deep"], [1.5, "sharp"]])
        self.assertEqual(result["duration"], 2.)
        for invalid in (dict(m_Time="-1", soundType="0"), dict(m_Time="nan", soundType="1"),
                        dict(m_Time="1", soundType="-1"), dict(m_Time="2.1", soundType="0")):
            with self.assertRaises(ValueError):
                schedule([invalid], ["deep", "sharp"], "soundType", 2)
