"""Check the weighted choice protocol with unrelated action names and field values."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_actor import MotionTable
from unity_motion_weights import motion_weights


SCRIPT = """
void OnEnter(State prev) {
    Enter(A.Idle);
    _base=Initial;
    _listen=0f;
    _nod=0f;
}
Actions Select() {
    float sum=_base+_listen+_nod;
    float n=Random.Range(0f,sum);
    Actions next=default;
    if (n < _base) { Default(); }
    else if (n < _base + _listen) {
        if (_wait.IsElapsedTargetTime()) { Listen(); } else { Default(); }
    } else { Nod(); }
    return next;
    void Default(){
        next=A.Idle;
        float h=(_wait.IsElapsedTargetTime()?(_base*Increase):0f);
        float i=(_waitNod.IsElapsedTargetTime()?(_base*NodRate):0f);
        _base-=h+i;
        _listen+=h;
        _nod+=i;
        _clock.ChangeTargetSecondsForRandom(Near,Far);
    }
    void Nod(){
        next=A.Nod;
        float k=_nod*Subtract;
        _base+=k;
        _nod-=k;
        _clock.SetTargetSeconds(Hold);
        _waitNod.SetTargetSeconds(Freeze);
        _waitNod.Watch.Restart();
    }
    void Listen(){
        next=A.Listen;
        Apply(ref _listen,ref _wait,Less,Lo,Hi,Cool);
    }
}
private void Apply(ref float amount, ref Clock wait,float portion,float lo,float hi,float cd) {
    float x=amount*portion;
    amount-=x;
    _base+=x;
    _clock.ChangeTargetSecondsForRandom(lo,hi);
    wait.SetTargetSeconds(cd);
    wait.Watch.Restart();
}
"""


def compile_group(script=SCRIPT, **changes):
    fields = dict(Initial=7, Increase=.25, NodRate=.125, Near=3, Far=9, Subtract=1,
                  Hold=1, Freeze=4, Less=.5, Lo=5, Hi=7.5, Cool=90)
    fields.update(changes)
    model = {"animations": [{"samplers": [{"input": 0}]}], "accessors": [{"max": [2.5]}]}
    graph = dict(parameters=[dict(name="Nod", type="trigger")],
                 states=[dict(name="Layer/Listening", loop=True, clip=0), dict(name="Layer/Idle", loop=True, clip=0),
                         dict(name="Nodding", clip=0), dict(name="Wait", clip=0)],
                 timeline=[{"from": "Nodding", "to": "Layer/Idle", "afterSeconds": .5},
                           {"from": "Wait", "to": "Layer/Listening", "afterSeconds": .8}],
                 transitions=[{"from": "Layer/Listening", "to": "Layer/Idle",
                               "conditions": [dict(parameter="Mode", op="!=", value=48)]},
                              {"from": "Layer/Idle", "to": "Wait",
                               "conditions": [dict(parameter="Mode", op="==", value=48)]},
                              {"from": "Layer/Idle", "to": "Nodding",
                               "conditions": [dict(parameter="Nod", op="==", value=True)]}])
    return motion_weights(script, fields, MotionTable(model, graph, {7: "Idle", 32: "Nod", 48: "Listen"}),
                          "Mode", "Idle")


class MotionWeights(unittest.TestCase):
    def test_amount_order_controls_intervals_and_timer_families(self):
        result = compile_group()
        self.assertEqual((result["initial"], result["interval"], result["delayOnEnter"]), (7, [3, 9], False))
        loop, trigger = result["choices"]
        self.assertEqual((loop["value"], loop["state"], loop["duration"]), (48, "Layer/Listening", 2.5))
        self.assertEqual((loop["add"], loop["take"], loop["delay"], loop["cooldown"]), (.25, .5, [5, 7.5], [90, 90]))
        self.assertEqual((trigger["trigger"], trigger["value"], trigger["delay"]), ("Nod", 32, [1, 1]))
        self.assertEqual(trigger["cooldown"], [4, 4])
        self.assertEqual(trigger["path"], ["Nodding"])
        self.assertEqual(loop["path"], ["Wait", "Layer/Listening"])
        changed = SCRIPT.replace("Enter(A.Idle);", "_clock.ChangeTargetSecondsForRandom(Near,Far);")
        self.assertTrue(compile_group(changed)["delayOnEnter"])

    def test_cooldown_can_use_its_own_range_without_resetting_the_interval(self):
        changed = SCRIPT.replace("_clock.SetTargetSeconds(Hold);", "").replace(
            "_waitNod.SetTargetSeconds(Freeze);", "_waitNod.ChangeTargetSecondsForRandom(Lo,Hi);")
        row = compile_group(changed)["choices"][1]
        self.assertEqual(row["cooldown"], [5, 7.5])
        self.assertNotIn("delay", row)

    def test_path_needs_a_finite_unconditional_route_back_to_its_own_base(self):
        from unity_motion_weights import follow
        links = [{"from": "a", "to": "b", "afterSeconds": 1},
                 {"from": "b", "to": "a", "afterSeconds": 1}]
        self.assertEqual(follow(links, "a", "b"), ["a"])
        with self.assertRaisesRegex(ValueError, "route"):
            follow(links, "a", "c")
        links[0]["conditions"] = [dict(parameter="missing")]
        with self.assertRaisesRegex(ValueError, "route"):
            follow(links, "a", "b")

    def test_invalid_source_bounds_do_not_leak_into_playback(self):
        for patch in ({"NodRate": .9}, {"Subtract": -1}, {"Far": 2}, {"Initial": 0}, {"Increase": "nan"},
                      {"Hold": 0}, {"Freeze": -4}, {"Hi": 3}, {"Less": "3"}):
            with self.subTest(patch=patch), self.assertRaises(ValueError):
                compile_group(**patch)

    def test_unknown_operators_and_mismatched_cooldowns_fail_closed(self):
        for old, new in (("_nod+=i", "_nod+=h"), ("_base-=h+i", "_base+=h+i"),
                         ("_waitNod.SetTargetSeconds", "_else.SetTargetSeconds"),
                         ("_base+_listen+_nod", "_base+_listen+_listen"), ("A.Nod;", "A.Typo;"),
                         ("amount-=x", "amount+=x"), ("_nod-=k", "_nod*=k"),
                         ("n < _base + _listen", "n < _base + _nod")):
            with self.subTest(old=old), self.assertRaises(ValueError):
                compile_group(SCRIPT.replace(old, new))
