"""An entry seek uses the full authored clip, then leaves normal Animator transitions available."""
import copy
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

from unity_companion_pose import bind_poses


class Rig:
    def __init__(self):
        self.rows = {"part": dict(node="lid", mesh="assets:/lid.gltf")}
        self.rows["alias"] = self.rows["part"]
        self.graph = dict(schemaVersion=6, initial="Hold", states=[
            dict(name="Hold", clip=0, loop=False), dict(name="Lift", clip=1, loop=False)
        ], transitions=[{"from": "Hold", "to": "Lift", "conditions": [
            dict(parameter="Raise", op="==", value=True)
        ]}])
        self.model = dict(accessors=[dict(max=[3.5]), dict(max=[4.25])],
                          animations=[{}, dict(samplers=[dict(input=1), dict(input=0)])])
        self.patch = dict(model=self.model, graph=self.graph)
        self.events = {"Tilt": dict(animator=dict(nodes=["lid"], fields=[["Lower", False], ["Raise", True]]))}

    def get_rig(self, anchor):
        assert anchor == self.rows["part"]
        return self.patch


class GraphEntryTest(unittest.TestCase):
    def test_seek_preserves_source_geometry_and_live_edges(self):
        rig = Rig()
        before = copy.deepcopy(rig.patch)
        bind_poses(rig, [{"pose": dict(event="Tilt", clipState="Lift")}], rig.events)
        self.assertEqual(rig.model, before["model"])
        self.assertEqual(rig.graph["transitions"], before["graph"]["transitions"])
        self.assertEqual(rig.graph["initial"], rig.patch["state"])
        self.assertEqual(rig.graph["states"][-1], dict(name=rig.patch["state"], clip=1, loop=False))
        self.assertEqual(rig.graph["timeline"], [
            {"from": rig.patch["state"], "to": "Lift", "afterSeconds": 0, "startSeconds": 4.25, "blendSeconds": 0}
        ])
        with self.assertRaises(ValueError):
            bind_poses(rig, [{"pose": dict(event="Tilt", clipState="Lift")}], rig.events)

    def test_rejects_mismatched_dispatch_unknown_clip_loop_or_invalid_duration(self):
        for key in ("loop", "trigger", "clip", "length", "alias", "linked", "missing"):
            rig = Rig()
            if key == "loop":
                rig.graph["states"][1]["loop"] = True
            if key == "trigger":
                rig.graph["transitions"][0]["to"] = "Hold"
            if key == "clip":
                rig.graph["states"][1]["clip"] = -1
            if key == "length":
                rig.model["accessors"][1]["max"][0] = float("nan")
            if key == "alias":
                rig.rows["alias"] = dict(node="lid", mesh="assets:/other.gltf")
            if key == "linked":
                rig.events["Tilt"]["animator"]["nodes"] = []
            if key == "missing":
                rig.events.clear()
            with self.subTest(key=key), self.assertRaises(ValueError):
                bind_poses(rig, [{"pose": dict(event="Tilt", clipState="Lift")}], rig.events)
