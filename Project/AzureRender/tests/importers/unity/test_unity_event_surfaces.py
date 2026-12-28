"""Compile forwarded SetActive callbacks against the event owner's actual animation graph."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools/importers/unity"))
from unity_event_surfaces import controller, sequence


PARENT = """void DeactivateAllObject(){box.Deactivate();}
bool SelectBox(){if(box==null){return false;} current=Goods.Red;box.Select();return true;}
void Roll(){box.Turn();}
void Pick(){box.ForStory();}
"""
SELECTOR = """Action v=kind switch{Goods.Red=>box.Jump(), _=>throw new Error(),}; actor.ChangeAnimation(v);"""
SOURCE = """void Select(){ Activate(last); }
void Activate(Kind k){Deactivate();switch(k){
    case Kind.C:head.SetActive(value:true);break;
    case Kind.D:tail.SetActive(value:true);break;}}
void Deactivate(){head.SetActive(value:false); tail.gameObject.SetActive(value:false);}
void ForStory(){Activate(Kind.C);last=Kind.C;}
void Turn(){switch(last){
    case Kind.C: head.SetActive(value:false); tail.SetActive(value:true);break;
    case Kind.D: tail.SetActive(value:false); head.SetActive(value:true);break;}}
Action Jump(){return last switch{Kind.C=>Actor.Action.Begin,Kind.D=>Actor.Action.End,_=>throw new Error(),};}
"""


def fixture():
    states = ["a/Begin","b/End","a/Spin","b/Spin","c/Start","c/Spin","a/Hold","d/Outside"]
    def events(i, name):
        return dict(clip=i, events=[dict(name=name, ordinal=0, seconds=0)])
    return dict(states=[dict(name=k, clip=i) for i,k in enumerate(states)],
                transitions=[{"from":"a/Begin", "to":"a/Spin",
                              "conditions":[dict(parameter="input", op="!=", value=0)]}],
                timeline=[{"from":states[i], "to":states[j]} for i,j in ((1,3),(4,5),(2,6),(6,7))],
                eventTracks=[events(i, name) for i,name in ((2,"Roll"),(3,"Roll"),(4,"Pick"),(5,"Roll"))])


def source(variant=SOURCE, select=SELECTOR):
    return controller(PARENT, variant, select, "box", "Goods", "Action", {"Pick","Roll"})


class SurfaceTests(unittest.TestCase):
    def test_variants_and_story_choose_the_same_parts_from_different_controllers(self):
        plan = source()
        states, events, cells = sequence(fixture(), "input", plan)
        self.assertEqual(cells[0], [])
        self.assertEqual(cells[states["a/Begin"]], ["head"])
        self.assertEqual(cells[events["Roll"]["a/Spin"]], ["tail"])
        self.assertEqual(cells[events["Roll"]["b/Spin"]], ["head"])
        self.assertEqual(cells[events["Pick"]["c/Start"]], ["head"])
        self.assertEqual(cells[states["a/Hold"]], ["tail"])
        self.assertNotIn("d/Outside", states)

    def test_direct_controller_guards_and_helper_methods(self):
        parent = PARENT.replace("void Pick(){box.ForStory();}","")
        text = """void Select(){ Activate(); }
        void Activate(){Set();} void Deactivate(){ head.SetActive(value:false); }
        void Set(){if(head!=null){head.SetActive(value:true);}}
        void Turn(){Deactivate();}"""
        selector = SELECTOR.replace("box.Jump()", "Actor.Action.Begin")
        plan = controller(parent, text, selector,"box","Goods","Action",{"Roll"})
        graph = fixture()
        graph["eventTracks"] = [graph["eventTracks"][0]]
        states, events, cells = sequence(graph,"input",plan)
        self.assertEqual(cells[states["a/Begin"]],["head"])
        self.assertEqual(events["Roll"]["a/Spin"],0)

    def test_missing_markers_and_unsupported_helpers_are_rejected(self):
        for invalid in (SOURCE.replace("last=Kind.C","last=Kind.D"),
                        SOURCE.replace("head.SetActive(value:false)","HideSomethingElse()"),
                        SOURCE.replace("tail.gameObject.SetActive(value:false);",""),
                        SOURCE.replace("tail.SetActive(value:true)","tail.SetActive(flag)")):
            with self.assertRaises(ValueError):
                source(invalid)
        graph = fixture()
        graph["timeline"].append({"from":"a/Begin", "to":"a/Hold"})
        with self.assertRaises(ValueError):
            sequence(graph,"input",source())
        graph=fixture()
        graph["eventTracks"].append(dict(clip=7, events=[dict(name="Roll", ordinal=0, seconds=1)]))
        with self.assertRaises(ValueError):
            sequence(graph,"input",source())
