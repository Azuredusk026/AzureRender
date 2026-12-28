"""Exercise nested animated props using tiny, independently authored skins."""
from copy import deepcopy
from pathlib import Path
import sys
import tempfile
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_mesh import Model


def example():
    source, target = Model(), Model()
    source.data["nodes"] = [{"name": "Case", "children": [1, 2]},
                            {"name": "Paper", "mesh": 0, "skin": 0}, {"name": "Hinge"}]
    target.data["nodes"] = [{"name": "Host", "children": [1]}, {"name": "Hand", "children": [2]},
                            {"name": "Case", "children": [3, 4]}, {"name": "Paper"}, {"name": "Hinge"}]
    for model, joint in ((source, 2), (target, 1)):
        matrices = (np.eye(4) * (1 if model is target else 2)).reshape((1, 16))
        model.data["skins"] = [{"joints": [joint], "inverseBindMatrices": model.accessor(matrices, "MAT4")}]
    attrs = {"POSITION": source.accessor([[0, 0, 0]], "VEC3"),
             "JOINTS_0": source.accessor([[0, 0, 0, 0]], "VEC4", 5123),
             "WEIGHTS_0": source.accessor([[1., 0., 0., 0.]], "VEC4")}
    source.data["materials"] = [{"name": "pulp"}]
    source.data["meshes"] = [{"primitives": [{"material": 0, "attributes": attrs,
                                              "indices": source.accessor([0, 0, 0], "SCALAR", 5123)}]}]
    source.data["animations"] = [{"name": "Held", "samplers": [
        {"input": source.accessor([0., .1], "SCALAR"), "output": source.accessor([[0., 0., 0.], [0., .1, 0.]], "VEC3")}],
        "channels": [{"target": {"node": 2, "path": "translation"}, "sampler": 0}]}]
    target.data["animations"] = [{"name": "Focus", "channels": [], "samplers": []}]
    graph = {"initial": "Idle", "states": [{"name": "Idle", "clip": 0}, {"name": "Use", "clip": 0}]}
    return target.finish(), source.finish(), graph


class NestedProp(unittest.TestCase):
    def test_show_surface_preserves_other_accessories_and_rejects_conflicting_targets(self):
        from unity_outfits import _activity
        rig, _, graph = example()
        for index in (1, 3):
            rig["nodes"][index].update(mesh=0, extensions={"AZURE_node_opacity": {"schemaVersion": 1, "opacity": 0}})
        rows = {"anchor": {"node": "rig", "meshNode": 1}, "detail": {"node": "rig", "meshNode": 3},
                "remote": {"node": "other", "meshNode": 3}, "outside": {"node": "item"}}
        args = {"anchor": "anchor", "state": "Use", "show": ["detail"]}
        for invalid in ({"hide": ["detail"]}, {"show": ["detail", "detail"]}, {"show": "detail"},
                        {"show": ["missing"]}, {"show": ["outside"]}, {"show": ["remote"]}):
            with self.assertRaises(ValueError):
                _activity(None, {}, rows, dict(args, **invalid), {"rig": {"graph": deepcopy(graph),
                                                                          "model": deepcopy(rig)}})
        _activity(None, {}, rows, args, {"rig": {"graph": graph, "model": rig}})
        self.assertEqual(rig["nodes"][1]["extensions"]["AZURE_node_opacity"]["opacity"], 0)
        self.assertEqual(rig["nodes"][3]["extensions"]["AZURE_node_opacity"]["opacity"], 1)
        self.assertIn("AZURE_node_opacity", rig["extensionsUsed"])

    def test_activity_defaults_preserve_transitions_and_reject_invalid_types(self):
        from unity_activity import initial_clip
        rig, _, graph = example()
        graph["parameters"] = [{"name": key, "type": kind, "default": value} for key, kind, value in
                               (("Job", "int", 0), ("Hold", "bool", False), ("Speed", "float", 0.),
                                ("Leave", "trigger", False))]
        graph["transitions"] = [{"from": "Use", "to": "Idle",
                                 "conditions": [{"parameter": "Job", "op": "!=", "value": 7}]}]
        before = deepcopy(graph)
        for bad in ([], {"Job": True}, {"Job": 2 ** 31}, {"Speed": float("nan")}, {"Leave": True},
                    {"Job": 7, "Hold": 1}, {"Other": 0}):
            with self.assertRaises(ValueError):
                initial_clip(rig, graph, "Use", bad)
            self.assertEqual(graph, before)
        initial_clip(rig, graph, "Use", {"Job": 7, "Hold": True, "Speed": .25})
        self.assertEqual([p["default"] for p in graph["parameters"]], [7, True, .25, False])
        self.assertEqual(graph["transitions"], before["transitions"])

    def test_initial_prop_state_applies_to_each_bake_and_rejects_missing_targets(self):
        from unity_outfits import prop_defaults
        view = {"menus": [{"items": [{"op": "prop", "value": {"node": "paper", "visible": False}}]}]}
        level = {"nodes": [{"id": "paper", "components": {"azure.renderable": {"data": {"visible": True}}}}]}
        levels = [deepcopy(level), deepcopy(level)]
        prop_defaults(levels, view)
        for doc in levels:
            self.assertFalse(doc["nodes"][0]["components"]["azure.renderable"]["data"]["visible"])
        with self.assertRaises(ValueError):
            prop_defaults([{"nodes": []}], view)
        view["menus"].append(deepcopy(view["menus"][0]))
        with self.assertRaises(ValueError):
            prop_defaults(levels, view)

    def test_prop_follows_hand_with_one_palette_and_bound_clip(self):
        from unity_activity import attach_prop, initial_clip, rows
        rig, prop, graph = example()
        before = deepcopy(prop)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder)
            clip = initial_clip(rig, graph, "Use")
            slots = attach_prop(path, rig, ["Hand", "Case"], prop, {"unity-slot-0": "colour"}, clip, "Held")
            self.assertEqual(graph["initial"], "Use")
            self.assertEqual(slots, {"unity-slot-0": "colour"})
            self.assertEqual(prop, before)
            skin, = rig["skins"]
            self.assertEqual(skin["joints"], [1, 4])
            self.assertEqual(rig["nodes"][3]["skin"], 0)
            self.assertEqual(rig["nodes"][3]["mesh"], 0)
            data = rows(path, rig, skin["inverseBindMatrices"], "MAT4")
            np.testing.assert_allclose(data[:, 0], [1, 2])
            attrs = rig["meshes"][0]["primitives"][0]["attributes"]
            np.testing.assert_array_equal(rows(path, rig, attrs["JOINTS_0"], "VEC4"), [[1, 1, 1, 1]])
            self.assertEqual(clip["channels"][0]["target"], {"node": 4, "path": "translation"})
            self.assertAlmostEqual(float(rows(path, rig, clip["samplers"][0]["output"], "VEC3")[1, 1]), .1)
            self.assertEqual(len(rig["animations"]), 1)

    def test_prop_events_delay_bone_keys_and_keep_a_single_skin(self):
        from unity_activity import attach_prop, rows
        rig, prop, _ = example()
        entry = {"name": "Turn", "channels": [], "samplers": []}
        rig["animations"].append(entry)
        bound = {}
        attach_prop(Path("."), rig, ["Hand", "Case"], prop, {"unity-slot-0": "page"}, rig["animations"][0],
                    "Held", events=[(entry, "Held", .35)], binding=bound)
        self.assertEqual(bound["joint"], 3)
        self.assertEqual(entry["channels"][0]["target"], {"node": 4, "path": "translation"})
        times = rows(Path("."), rig, entry["samplers"][0]["input"], "SCALAR")
        np.testing.assert_allclose(times.ravel(), [.35, .45])
        self.assertEqual(len(rig["skins"]), 1)

    def test_ambiguous_paths_and_unknown_states_fail(self):
        from unity_activity import attach_prop, initial_clip
        rig, prop, graph = example()
        with self.assertRaises(ValueError):
            initial_clip(rig, graph, "Absent")
        rig["nodes"][1]["children"].append(2)
        with self.assertRaises(ValueError):
            attach_prop(Path("."), rig, ["Hand", "Case"], prop, {}, rig["animations"][0], "Held")

    def test_rejects_external_buffer_paths_and_unmapped_joints(self):
        from unity_activity import attach_prop, rows
        rig, prop, _ = example()
        bad = deepcopy(prop)
        bad["buffers"][0]["uri"] = "../alien.bin"
        with self.assertRaises(ValueError):
            rows(Path("."), bad, bad["skins"][0]["inverseBindMatrices"], "MAT4")
        prop["skins"][0]["joints"] = [4]
        with self.assertRaises(ValueError):
            attach_prop(Path("."), rig, ["Hand", "Case"], prop, {}, rig["animations"][0], "Held")

    def test_shift_merges_collapsed_native_keys_and_matching_values(self):
        from unity_activity import attach_prop, rows
        import base64
        for spline in (False, True):
            rig, prop, _ = example()
            motion = prop["animations"][0]
            sampler = motion["samplers"][0]
            times = prop["accessors"][sampler["input"]]
            data = prop["buffers"][0]
            prefix, content = data["uri"].split(",")
            raw = bytearray(base64.b64decode(content))
            offset = prop["bufferViews"][times["bufferView"]]["byteOffset"]
            np.frombuffer(raw, "<f4", 2, offset)[:] = [0, 1.e-9]
            if spline:
                sampler["interpolation"] = "CUBICSPLINE"
                view = prop["bufferViews"][prop["accessors"][sampler["output"]]["bufferView"]]
                view.update(byteOffset=len(raw), byteLength=72)
                raw.extend(np.arange(18, dtype="<f4").tobytes())
                prop["accessors"][sampler["output"]]["count"] = 6
            data.update(uri=prefix + "," + base64.b64encode(raw).decode(), byteLength=len(raw))
            entry = {"name": "Turn", "channels": [], "samplers": []}
            attach_prop(Path("."), rig, ["Hand", "Case"], prop, {"unity-slot-0": "page"},
                        rig["animations"][0], "Held", events=[(entry, "Held", .5)])
            shifted = entry["samplers"][0]
            np.testing.assert_array_equal(rows(Path("."), rig, shifted["input"], "SCALAR"), [[.5]])
            expected = np.arange(9, 18).reshape(3, 3) if spline else [[0., .1, 0.]]
            np.testing.assert_allclose(rows(Path("."), rig, shifted["output"], "VEC3"), expected)
            self.assertEqual(times["count"], 2)
