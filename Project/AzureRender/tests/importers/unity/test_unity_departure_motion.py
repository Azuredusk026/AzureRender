"""Validate motion-parameter guards independently of controller state names."""
from pathlib import Path
from types import SimpleNamespace
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_departure_motion import destination, loop_after


def graph():
    table = SimpleNamespace(graph={},states={"Room/Leave":{}, "Room/Show":dict(loop=True)})
    table.reference = lambda key: dict(value=53)
    table.motion = lambda key,state: dict(state=state, value=53)
    table.graph["transitions"] = [
        dict(to="Stage/Leave",conditions=[dict(parameter="Activity",op="==",value=18)]),
        dict(to="Room/Leave",conditions=[dict(parameter="Activity",op="==",value=53)])]
    table.graph["timeline"] = [{"from":"Room/Leave","to":"Room/Show"}]
    return table


class DepartureMotion(unittest.TestCase):
    def test_duplicate_leaf_is_disambiguated_by_integer_guard(self):
        table = graph()
        result = destination(table, "Activity", "Go", "Leave")
        self.assertEqual(result, dict(value=53,state="Room/Leave"))
        table.graph["transitions"][0]["conditions"][0]["value"] = 53
        with self.assertRaises(ValueError):
            destination(table, "Activity", "Go", "Leave")
        with self.assertRaises(ValueError):
            destination(table, "Other", "Go", "Leave")

    def test_wait_for_the_loop_linked_to_the_selected_motion(self):
        table = graph()
        self.assertEqual(loop_after(table,"Room/Leave"),"Room/Show")
        table.states["Room/Show"]["loop"] = False
        with self.assertRaises(ValueError):
            loop_after(table,"Room/Leave")
        table.states["Room/Show"]["loop"] = True
        table.graph["timeline"].append(dict(table.graph["timeline"][0]))
        with self.assertRaises(ValueError):
            loop_after(table,"Room/Leave")
