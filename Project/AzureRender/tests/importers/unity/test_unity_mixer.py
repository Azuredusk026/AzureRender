import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))

from unity_mixer import mixer_options, mount_mixer


def clip(key):
    return {"key": key, "asset": "assets:/" + key + ".ogg"}


class MixerTests(unittest.TestCase):
    def options(self):
        return {"mixer": {"groups": {"ambient": "Beds", "system": "Fx", "interaction": "Room", "voice": "Speech"},
                          "cues": {"buy": "Success"}},
                "master": {"mix": {"Beds": .55, "Fx": .25, "Room": .6, "Speech": .5},
                           "environments": [{"key": k, "loop": k, "label": "ui_"+k} for k in ("field", "cafe")],
                           "loops": [clip("cafe"), clip("field")], "system": [clip("Success")],
                           "interaction": [clip("Dial")], "voices": {"intro": "assets:/hello.ogg"}}}

    def test_motion_one_shots_are_independent_lazy_sources(self):
        options = self.options()
        master = options["master"]
        master["interaction"].append(clip("Steps"))
        master["motionAudio"] = {"sounds": ["Dial", "Steps"]}
        options = mixer_options(options)
        graph = options["mixerGraph"]
        nodes = []
        mount_mixer(nodes, options)
        mount_mixer(nodes, options)
        self.assertEqual(len(nodes), 7)
        self.assertEqual(len(set(graph["effectNodes"].values())), 2)
        for name, node in graph["effectNodes"].items():
            item, = [row for row in nodes if row["id"] == node]
            src = item["components"]["azure.audio-source"]["data"]
            self.assertFalse(src["enabled"] or src["autoplay"] or src["loop"])
            self.assertEqual(src["asset"], clip(name)["asset"])
            self.assertIn("azure.audio-mix", item["components"])
        graph["effectNodes"]["Steps"] = graph["channels"]["voice"]
        with self.assertRaises(ValueError):
            mount_mixer(nodes, options)

    def test_each_persistent_loop_has_a_stable_lazy_source(self):
        opts = mixer_options(self.options())
        graph = opts["mixerGraph"]
        nodes = []
        mount_mixer(nodes, opts)
        mount_mixer(nodes, opts)
        self.assertEqual(len(nodes), 5)
        by_id = {n["id"]: n["components"] for n in nodes}
        for key in ("cafe","field"):
            data = by_id[graph["loops"][key]]["azure.audio-source"]["data"]
            self.assertEqual(data["asset"], clip(key)["asset"])
            self.assertTrue(data["loop"])
            self.assertFalse(data["enabled"] or data["autoplay"])
            self.assertIn("azure.audio-mix", by_id[graph["loops"][key]])
        other = self.options()
        other["master"]["loops"].reverse()
        self.assertEqual(mixer_options(other)["mixerGraph"]["loops"], graph["loops"])
        self.assertEqual(graph["groups"]["ambient"], .55)
        self.assertEqual(graph["channels"]["voice"], "mix-voice")
        self.assertFalse(by_id[graph["channels"]["voice"]]["azure.audio-source"]["data"]["loop"])

    def test_screen_power_routes_get_independent_dormant_voices(self):
        opts = mixer_options(self.options())
        graph = opts["mixerGraph"]
        graph["noise"] = {"layer": {"node": "isolated", "sound": "Dial"}}
        nodes = []
        mount_mixer(nodes, opts)
        by_id = {n["id"]: n["components"] for n in nodes}
        source = by_id["isolated"]["azure.audio-source"]["data"]
        self.assertEqual(source["asset"], "assets:/Dial.ogg")
        self.assertFalse(source["enabled"] or source["loop"] or source["autoplay"])
        self.assertIn("azure.audio-mix", by_id["isolated"])
        graph["noise"]["layer"]["node"] = graph["channels"]["interaction"]
        with self.assertRaises(ValueError):
            mount_mixer([], opts)

    def test_orphan_source_unknown_cue_or_foreign_node_is_rejected(self):
        opts = self.options()
        opts["master"]["loops"][0]["key"] = "unknown"
        with self.assertRaisesRegex(ValueError, "loop"):
            mixer_options(opts)
        opts = self.options()
        opts["mixer"]["cues"]["buy"] = "Missing"
        with self.assertRaisesRegex(ValueError, "cue"):
            mixer_options(opts)
        opts = mixer_options(self.options())
        with self.assertRaisesRegex(ValueError, "occupied"):
            mount_mixer([{"id": "mix-voice", "components": {}}], opts)

    def test_pool_size_covers_overlapping_markers_across_timeline_wrap(self):
        opts = self.options()
        opts["master"]["events"] = [dict(clip("boom"), seconds=1.4)]
        opts["sequences"] = {"sun": {"marks": [[.1, "boom"], [.25, "boom"], [2.95, "boom"]], "duration": 3.}}
        output = mixer_options(opts)
        ids = output["mixerGraph"]["markers"]
        self.assertEqual(len(set(ids)), 3)
        nodes = []
        mount_mixer(nodes, output)
        self.assertEqual(len(nodes), 9)
        for node in nodes:
            if node["id"] in ids:
                spec = node["components"]["azure.audio-source"]["data"]
                self.assertEqual(spec["asset"], "assets:/boom.ogg")
                self.assertFalse(spec["loop"] or spec["enabled"])

    def test_score_can_borrow_an_event_and_a_playlist_clip_for_initial_mount(self):
        opts = self.options()
        opts["story"] = {"shelves": {"stories": {}}}
        opts["master"].update(loops=[], environments=[], events=[dict(clip("wind"), seconds=2.)], direction=[],
                              music=[dict(title="song", asset="assets:/song.ogg")])
        with self.assertRaisesRegex(ValueError, "mix bus"):
            mixer_options(opts)
        opts["mixer"]["groups"]["music"] = "Score"
        opts["master"]["mix"]["Score"] = .6
        result = mixer_options(opts)
        nodes = []
        mount_mixer(nodes, result)
        for bus, asset in (("direction", "song"), ("scenery", "wind")):
            ref = result["mixerGraph"]["channels"][bus]
            data = next(n for n in nodes if n["id"] == ref)["components"]["azure.audio-source"]["data"]
            self.assertFalse(data["enabled"] or data["loop"])
            self.assertEqual(data["asset"], clip(asset)["asset"])
        del opts["mixer"]["groups"]["ambient"]
        with self.assertRaisesRegex(ValueError, "mix bus"):
            mixer_options(opts)

    def test_transient_beds_are_independent_of_owned_loops_and_repeatable(self):
        opts = self.options()
        opts["story"] = {"shelves":{"stories":{}}}
        result = mixer_options(opts)
        graph = result["mixerGraph"]
        ids = [graph["channels"]["scenery"], "extra-speaker"]
        graph["score"] = {"beds":ids}
        nodes = []
        mount_mixer(nodes, result)
        mount_mixer(nodes, result)
        for key in ids:
            bound = [n for n in nodes if n["id"] == key]
            self.assertEqual(len(bound), 1)
            self.assertFalse(bound[0]["components"]["azure.audio-source"]["data"]["enabled"])
            self.assertIn("azure.audio-mix", bound[0]["components"])
        graph["score"]["beds"] = [ids[0], graph["loops"]["field"]]
        with self.assertRaisesRegex(ValueError, "ambient"):
            mount_mixer([], result)
