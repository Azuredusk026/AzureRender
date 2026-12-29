"""Selective debits and alternate gestures are recovered from source expressions."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_activity_weights import allocation, variants, weighted
from unity_actor import MotionTable


GAIN = """
float c=(pause.IsElapsedTargetTime()?(budget*Ratio):0f);
float d=(wait.IsElapsedTargetTime()?(budget*Extra):0f);
budget-=c;
other+=d;
think+=c;
"""
SCRIPT = """
void OnEnter(State last) {
  animator.ChangeAnimation(X.AnimationType.Loop);
  t.ChangeTargetSecondsForRandom(A,B);budget=Initial;think=0f;other=0f;
  wait.SetTargetSeconds(Start);
}
void OnExit(State next){pause.SetTargetSeconds(0f);}
X.AnimationType GetNextAnimation(){
  float sum=budget+think+other;
  float sample=Random.Range(0f,sum);
  X.AnimationType value;
  if(sample<budget){value=X.AnimationType.Loop;
"""+GAIN+"""
     t.ChangeTargetSecondsForRandom(A,B);
  }else if(sample<budget+think){
     value=X.AnimationType.Alt;
     float amount=think*Ratio;think-=amount;budget+=amount;
     t.ChangeTargetSecondsForRandom(A,B);pause.SetTargetSeconds(Cd);pause.Watch.Restart();
  }else{
     value=X.AnimationType.More;
     float share=other*Extra;other-=share;budget+=share;
     wait.SetTargetSeconds(Cd);wait.Watch.Restart();
  }
  return value;
}
"""


class SourceWeights(unittest.TestCase):
    def test_only_subtracted_terms_debit_the_base(self):
        self.assertEqual(allocation(GAIN,"budget",["think","other"]),
            ({"think":("pause","Ratio"),"other":("wait","Extra")},{"think"}))
        for expr in ("budget-=missing;","budget-=c+c;","budget-=d+z;"):
            with self.subTest(expr=expr),self.assertRaises(ValueError):
                allocation(GAIN.replace("budget-=c;",expr),"budget",["think","other"])

    def test_assignment_recovers_toggle_and_random_alternatives(self):
        self.assertEqual(variants("X.AnimationType.Drink"), (["Drink"],{}))
        self.assertEqual(variants("(prev=((prev==X.AnimationType.One)?X.AnimationType.Two:X.AnimationType.One))"),
                         (["One","Two"],dict(alternate=True)))
        self.assertEqual(variants("((!(Random.value<=0.2f))?X.AnimationType.B:X.AnimationType.A)"),
                         (["A","B"],dict(probability=.2)))
        for expr in ("((!(Random.value<=2f))?X.AnimationType.B:X.AnimationType.A)",
                     "(prev=((other==X.AnimationType.One)?X.AnimationType.Two:X.AnimationType.One))",
                     "X.AnimationType.A+2"):
            with self.assertRaises(ValueError):
                variants(expr)

    def test_waiting_charge_and_persistent_cooldown(self):
        fields=dict(A=2,B=3,Cd=11,Initial=100,Start=20,Ratio=.1,Extra=.03)
        names={0:"Loop",2:"Alt",4:"More"}
        states=[dict(name=k,clip=0,loop=True) for k in names.values()]
        transitions=[{"from":"Loop","to":k,"conditions":[dict(parameter="Key",op="==",value=i)]}
                     for i,k in names.items() if i>0]
        model=dict(animations=[dict(samplers=[dict(input=0)])],accessors=[{"max":[3]}])
        table=MotionTable(model,dict(states=states,transitions=transitions,parameters=[],timeline=[]),names)
        def run(script):
            return weighted(script,fields,table,"Key",table.motion("Loop"))
        plan=run(SCRIPT)
        a,b=plan["choices"]
        self.assertEqual(a["path"],["Alt"])
        self.assertFalse(a.get("free"))
        self.assertEqual((b["state"],b["cooldown"],b["start"]), ("More",[11,11],20))
        self.assertTrue(b["free"] and b["keepCooldown"])
        for a,b in (("other-=share","think-=share"),("wait.Watch","pause.Watch"),
                    ("sample<budget+think","sample<budget+other")):
            with self.assertRaises(ValueError):
                run(SCRIPT.replace(a,b))
