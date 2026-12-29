"""Non-unique terminal transitions and freshly poured drink guards."""
from pathlib import Path
import sys
import unittest
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_activity_states import heat_seconds, finish_targets, maker_path


class SpecialtyRules(unittest.TestCase):
    def test_first_sip_deadline_comes_from_the_filled_level_and_clock(self):
        source = """public bool IsHot(){
            if(_isColdDrink){return false;}
            if(_drinkRemainAmount==3){
               float age=(Time.time-_lastPourHotDrinkTimeSeconds)/60f;
               if(_lastPourHotDrinkTimeSeconds>=0f && age<7.5f){return true;}
            }
            return false;
        }"""
        self.assertEqual(heat_seconds(source,3),450)
        for a,b in (("==3","==4"),("<7.5f",">7.5f"),("age<","other<"),("if(_isCold","if(!_isCold")):
            with self.subTest(a=a), self.assertRaises(ValueError):
                heat_seconds(source.replace(a,b),3)

    def test_retain_the_first_reachable_end_and_the_requested_end(self):
        cond = dict(parameter="Mode",op="==",value=82)
        edges = [{"from":"idle","to":t,"conditions":[cond]} for t in ("short","full")]
        rows = finish_targets(edges,"Mode","idle",82,"full")
        self.assertEqual(rows,["short","full"])
        with self.assertRaises(ValueError):
            finish_targets(edges,"Mode","idle",82,"unbound")
        with self.assertRaises(ValueError):
            finish_targets(edges,"Mode","idle",86,"full")
        edges[0]["afterSeconds"]=.8
        with self.assertRaises(ValueError):
            finish_targets(edges,"Mode","idle",82,"full")

    def test_maker_must_start_before_refill_and_leave_its_loop(self):
        edges = [dict(parameter="Mode", op="==", value=7)]
        graph = dict(states=[dict(name="pour", loop=True)],
                     transitions=[dict(conditions=edges, to="start", **{"from": "base"})],
                     timeline=[{"from": start, "to": end} for start, end in
                               (("start", "pour"), ("pour", "out"), ("out", "sit"), ("sit", "base"))],
                     eventTracks=[dict(clip=0, events=[dict(name="on")]), dict(clip=1, events=[dict(name="fill")])])
        names = ["start", "pour", "out"]
        table = SimpleNamespace(graph=graph, states={name: dict(clip=i) for i, name in enumerate(names)})
        sounds = dict(events=dict(on=dict(keys=["machine"]), fill=dict(change="hot")))
        args = table, "Mode", dict(state="base", value=3), dict(value=7), names, sounds
        self.assertEqual(maker_path(*args), dict(path=names, value=7, play="on", fill="fill"))
        graph["eventTracks"][0]["clip"], graph["eventTracks"][1]["clip"] = 1, 0
        with self.assertRaises(ValueError):
            maker_path(*args)
        graph["timeline"].pop()
        with self.assertRaises(ValueError):
            maker_path(*args)
