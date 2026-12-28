"""Confirm a nested action selector against a synthetic Animator and distinct field names."""
from pathlib import Path
import sys
from types import SimpleNamespace
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_action_pool import action_pool, mount_guide
from unity_actor import MotionTable


CELL = """
class Meter {
 public void InitAll(){amount=0f; InitStopWatch();}
 public void InitStopWatch(){watch.Watch.Stop();watch.SetTargetSeconds(0f);}
 public float UpdatePossibilityAmount(float sum) {
    float delta=sum*portion;
    if(watch.IsElapsedTargetTime()){amount+=delta;}
    return delta;
 }
 public float UseAction() {
    float n=amount*discount;amount-=n;
    watch.SetTargetSeconds(cool);watch.Watch.Restart();return n;
 }
}
"""
CONTROLLER = """
Meter nod;
Meter bow;
void OnRegisterToStateMachine(){total=initial;nod.InitAll();bow.InitAll();}
void OnExit(State other){ChangeLookScaleAnimation(0f,.75f);nod.InitStopWatch();bow.InitStopWatch();}
void Choose(){
 switch(target){
  case Mode.Sit: case Mode.Nod: ChangeLookScaleAnimation(1f,1.2f);break;
  case Mode.Bow: ChangeLookScaleAnimation(.25f,2f);break;
 }
 float limit=total+nod.amount+bow.amount;
 float sample=Random.Range(0f,limit);
 Mode key=Mode.Sit;
 if(sample<total){
   key=Mode.Sit;
   float cost1=nod.UpdatePossibilityAmount(total);
   float cost2=bow.UpdatePossibilityAmount(total);
   total-=cost1+cost2;
   timer.ChangeTargetSecondsForRandom(lo,hi);
 }else if(sample<total+nod.amount){
   key=Mode.Nod;float a=nod.UseAction();total+=a;
   timer.ChangeTargetSecondsForRandom(lo,hi);
 }else{
   key=Mode.Bow;float b=bow.UseAction();total+=b;
   timer.ChangeTargetSecondsForRandom(low,high);
 }
 return key;
}
"""


def compile_pool(controller=CONTROLLER, cell=CELL, **changes):
    def edge(a, b, op, value):
        return dict(to=b, **{"from": a}, conditions=[dict(parameter="index", op=op, value=value)])
    graph = dict(states=[dict(name=name, loop=i < 2, clip=0) for i, name in enumerate(["Sit", "Bow", "Nod"])],
                 parameters=[], transitions=[edge("Sit", "Nod", "==", 7), edge("Nod", "Sit", "!=", 7),
                                              edge("Sit", "Bow", "==", 11), edge("Bow", "Sit", "!=", 11)],
                 timeline=[])
    model = dict(animations=[dict(samplers=[dict(input=0)])], accessors=[dict(max=[.3])])
    source = dict(initial=250, lo=4, hi=8, low=11, high=17,
                  nod=dict(amount=0, portion=.1, discount=1, cool=8),
                  bow=dict(amount=0, portion=.4, discount=.75, cool=3))
    source.update(changes)
    table = MotionTable(model, graph, {4: "Sit", 7: "Nod", 11: "Bow"})
    return action_pool(controller, cell, source, table, "index")


class ActionPool(unittest.TestCase):
    def test_derive_order_durations_parameters_and_look(self):
        base, plan = compile_pool()
        self.assertEqual(base["value"], 4)
        self.assertEqual(plan["looks"], {"4": [1, 1.2], "7": [1, 1.2], "11": [.25, 2], "exit": [0, .75]})
        self.assertEqual(plan["interval"], [4, 8])
        self.assertTrue(plan["persistent"])
        first, second = plan["choices"]
        self.assertEqual((first["value"], first["add"], first["duration"]), (7, .1, .3))
        self.assertEqual((second["delay"], second["take"], second["cooldown"]), ([11, 17], .75, [3, 3]))

    def test_ambiguous_or_modified_transfer_is_not_accepted(self):
        for value in ("return 0f;", "return amount;"):
            with self.assertRaises(ValueError):
                compile_pool(cell=CELL.replace("return delta;", value))
        for old, new in [("nod.UseAction", "bow.UseAction"), ("case Mode.Sit:", ""),
                         ("total+nod.amount)", "total+bow.amount)"), ("total+=b", "total-=b"),
                         ("nod.InitStopWatch();", ""), ("total-=cost1+cost2", "total-=cost2"),
                         ("1f,1.2f", "1f,-1.2f")]:
            with self.subTest(old=old), self.assertRaises(ValueError):
                compile_pool(CONTROLLER.replace(old, new))
        with self.assertRaises(ValueError):
            compile_pool(initial=0)
        with self.assertRaises(ValueError):
            compile_pool(bow=dict(amount=0, portion=.95, discount=.1, cool=2))

    def test_guide_is_bound_by_reference_hidden_and_noninteractive(self):
        def ref(n):
            return dict(fileID=str(n))
        def obj(**data):
            return SimpleNamespace(data=data)
        docs = {"1": obj(m_GameObject=ref(2), icon=ref(3), first=ref(6), rare=ref(7)),
                "3": obj(m_GameObject=ref(4), m_Sprite=ref(6))}
        canvas = SimpleNamespace(documents=docs, transforms={"8": obj(m_GameObject=ref(2), m_Father=ref(5)),
                                                            "5": obj(m_GameObject=ref(99))},
                                 options={"canvas": "99"}, controls=[], layout=SimpleNamespace(extent=[900, 600]),
                                 resolver=lambda sprite: sprite["fileID"]+".png")
        def node(key, parent):
            self.assertEqual((key, parent[0]), ("8", [900, 600]))
            self.assertIn("2", canvas.options["initiallyHidden"])
            canvas.controls.extend([dict(id="unity-2", kind="container", initiallyVisible=False),
                                    dict(id="unity-4", kind="image", initiallyVisible=False, texture="6.png")])
            return "bound"
        canvas.node = node
        view, ids = {}, set()
        rule = {"image": "icon", "normal": "first", "special": "rare"}
        self.assertEqual(mount_guide(canvas, rule, view, ids), "bound")
        self.assertEqual(view["guide"], dict(id="unity-2", image="unity-4-graphic",
                                            normal="assets:/6.png", special="assets:/7.png"))
        self.assertEqual(canvas.options, {"canvas": "99"})
        with self.assertRaises(ValueError):
            mount_guide(canvas, rule, view, ids)

    def test_loop_uses_pointer_keys_and_compacts_identical_poses(self):
        from unity_sprite_sequence import sequence
        clip = dict(m_AnimationClipSettings=dict(m_StopTime="2", m_LoopTime="1"),
                    m_SampleRate="10", m_Name="Coin",
                    m_PPtrCurves=[dict(path="A", classID="114", curve=[
                        dict(time="0", value="bright"), dict(time=".5", value="dim"),
                        dict(time="1.5", value="dim")])],
                    m_FloatCurves=[dict(path="A", attribute="m_AnchoredPosition.x", curve=dict(m_Curve=[
                        dict(time="0", value="0", inSlope="0", outSlope="-Infinity"),
                        dict(time="1", value="0", inSlope="0", outSlope="0"),
                        dict(time="2", value="2", inSlope="0", outSlope="0")]))])
        icon = dict(name="A", id="outer", scale=[1, 1], alpha=1, anchoredPosition=[0, 0])
        canvas = SimpleNamespace(layout=SimpleNamespace(length=lambda x: str(x)+"px"), css=[],
                                 resolver=lambda ref: ref+".png")
        plan = sequence(canvas, "normal", "root", icon, clip)
        self.assertEqual((plan["duration"], plan["rate"]), (2, 10))
        self.assertEqual(plan["steps"][:2], [[0, "normal-0", "assets:/bright.png"],
                                            [5, "normal-0", "assets:/dim.png"]])
        self.assertEqual(len(canvas.css), 10)
        self.assertIn("translateX", canvas.css[-1])
        for t in ["0", "1.6", "nan"]:
            clip["m_PPtrCurves"][0]["curve"][1]["time"] = t
            with self.assertRaises(ValueError):
                sequence(canvas, "normal", "root", icon, clip)
