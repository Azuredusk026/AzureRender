"""Immediate layout bindings must seek the imported desk rig, leaving normal events intact."""
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))

SOURCE = """
private Surface _deskType = Surface.Flat;
public void ImmediateChangeDeskType(Surface current=Surface.None) {
    Layout currentAnimationType=_currentAnimationType;
    switch(current) {
        case Surface.Flat: CloseBook(); currentAnimationType=Layout.CloseBook; break;
        case Surface.Open: OpenBook(); currentAnimationType=Layout.OpenBook; break;
        default: currentAnimationType=_currentAnimationType; break;
    }
    _anim.Play(currentAnimationType.ToString(), 0, 1f);
}
public void OpenBook(){Play(Layout.OpenBook);_currentAnimationType=Layout.OpenBook;_deskType=Surface.Open;}
public void CloseBook(){Play(Layout.CloseBook);_currentAnimationType=Layout.CloseBook;_deskType=Surface.Flat;}
public void ImmediateChangeDeskUseObjectAnimation(Person.Movement move){
    switch(move){
      case Person.Movement.Hold:
      case Person.Movement.Turn:ShowBook();break;
      case Person.Movement.Write:ShowInk();break;
    }
}
"""


def patch():
    keys = ["Idle", "OpenBook", "CloseBook"]
    return {"model": {"animations": [{"samplers": [{"input": i}]} for i in range(3)],
                      "accessors": [{"max": [t]} for t in [0, 1.7, 2.3]]},
            "graph": {"states": [dict(name=k, clip=i, loop=False) for i, k in enumerate(keys)],
                      "parameters": [dict(name="Mode", type="int", default=0)],
                      "transitions": [{"from": k, "to": n, "blendSeconds": 0,
                                       "conditions": [dict(parameter="Mode", op="==", value=v)]}
                                      for k in keys for n, v in zip(keys[1:], [2, 4]) if k != n]}}


class StageBindings(unittest.TestCase):
    def test_source_switches_match_motion_events(self):
        from unity_stage_objects import controller
        items = controller(SOURCE, "Movement", {"Hold": 4, "Turn": 5, "Write": 7})
        self.assertEqual(items["initial"], "Flat")
        self.assertEqual(items["enum"], "Layout")
        self.assertEqual(items["states"], {"Flat": "CloseBook", "Open": "OpenBook"})
        self.assertEqual(items["targets"], {"OpenBook": "Open", "CloseBook": "Flat"})
        self.assertEqual(items["props"], {"4": "ShowBook", "5": "ShowBook", "7": "ShowInk"})
        self.assertIsNone(controller("// void ImmediateChangeDeskType() {}", "Motion", {}))
        for bad in [SOURCE.replace("0, 1f", "0, 0f"), SOURCE.replace("Surface.Open;", "Surface.Flat;"),
                    SOURCE.replace("Turn:", "Impossible:")]:
            with self.assertRaises(ValueError):
                controller(bad, "Movement", {"Hold": 4, "Turn": 5, "Write": 7})

    def test_entry_states_use_exact_or_unambiguous_short_names(self):
        from types import SimpleNamespace
        from unity_stage_objects import entry_states
        table = SimpleNamespace(ids={"Read": 0, "Open": 2, "Wait": 4, "Walk": 6},
                                states={"Read", "Restart/Read", "Desk/Open", "A/Wait", "B/Wait"})
        self.assertEqual(entry_states(table, {"2": "ShowBook"}), {"0": "Read", "2": "Desk/Open"})
        for missing in ("4", "6", "7"):
            with self.assertRaisesRegex(ValueError, "stationary motion " + missing):
                entry_states(table, {missing: "Hold"})

    def test_immediate_state_uses_end_sample_and_preserves_later_moves(self):
        from unity_stage_objects import add_seeks
        rig = patch()
        graph = rig["graph"]
        before = list(graph["transitions"])
        add_seeks(rig, "Mode", {"OpenBook": -1, "CloseBook": -2})
        self.assertEqual(graph["transitions"][:len(before)], before)
        by_name = {s["name"]: s for s in graph["states"]}
        self.assertEqual(len(by_name), 5)
        for name in by_name:
            edges = [e for e in graph["transitions"] if e["from"] == name]
            for mode, clip, seconds in ((-1, 1, 1.7), (-2, 2, 2.3), (2, 1, 0), (4, 2, 0)):
                matches = [e for e in edges if e["conditions"][0]["value"] == mode]
                self.assertLessEqual(len(matches), 1)
                if matches:
                    edge, = matches
                    self.assertEqual(edge.get("startSeconds", 0), seconds)
                    self.assertEqual(by_name[edge["to"]]["clip"], clip)
                    self.assertNotEqual(name, edge["to"])
                else:
                    self.assertEqual(by_name[name]["clip"], clip)
        for invalid in ({"OpenBook": 2}, {"OpenBook": 0}, {"Bad": -1}, {"OpenBook": -1, "CloseBook": -1}):
            with self.assertRaises(ValueError):
                add_seeks(patch(), "Mode", invalid)
        rig = patch()
        rig["graph"]["states"][1]["loop"] = True
        with self.assertRaises(ValueError):
            add_seeks(rig, "Mode", {"OpenBook": -1})
