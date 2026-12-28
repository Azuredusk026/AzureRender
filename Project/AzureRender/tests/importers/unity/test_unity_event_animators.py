"""Resolve forwarded animator methods from the source component switch."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_event_animators import compile_methods, visibility_methods


TYPED = """
public enum Mode { Still=0, Fire=10, Stop=11, SitDown=50 }
public void Enter(){ Dispatch(Mode.SitDown); }
public void Other(){ Dispatch(Mode.Fire); }
public void Off(){ Dispatch(Mode.Still); }
void Dispatch(Mode key){
    body.ResetTrigger(Mode.Fire.ToString());
    body.ResetTrigger(Mode.Stop.ToString());
    switch(key){
    case Mode.SitDown: body.SetInteger("Index",(int)key);body.Play(key.ToString(),0,0f);break;
    case Mode.Still: body.SetInteger("Index",(int)key);break;
    default: body.SetTrigger(key.ToString());break;
    }
}
"""
GRAPH = dict(parameters=[dict(name="Index", type="int"),dict(name="Fire", type="trigger"),
                         dict(name="Stop", type="trigger")],
             states=[dict(name="SitDown", clip=0), dict(name="Rising",clip=1)],
             transitions=[dict(to="Rising", conditions=[dict(parameter="Fire",op="==",value=True)])])
RULE = dict(enum="Mode", dispatch="Dispatch", controllers=["body"])


class EventAnimatorTests(unittest.TestCase):
    def test_callback_arguments_and_source_switch_override_name_shape(self):
        rules = compile_methods(TYPED, RULE, {"Enter","Other","Off","Ignored"}, [GRAPH])
        self.assertEqual(set(rules), {"Enter","Other","Off"})
        self.assertEqual(rules["Enter"], {"fields": [["Fire", False],["Stop",False],["Index",50]], "state":"SitDown"})
        self.assertEqual(rules["Off"]["fields"][-1], ["Index",0])
        self.assertEqual(rules["Other"], {"fields":[["Fire",True],["Stop",False]]})

    def test_unbound_controller_is_a_diagnostic(self):
        for g in (dict(GRAPH, states=[]), dict(GRAPH, parameters=GRAPH["parameters"][1:]),
                  dict(GRAPH, parameters=GRAPH["parameters"][:2])):
            with self.assertRaises(ValueError):
                compile_methods(TYPED, RULE, {"Enter"}, [GRAPH,g])
        with self.assertRaises(ValueError):
            compile_methods(TYPED.replace("body.Play(", "body.Fade("), RULE, {"Enter"}, [GRAPH])

    def test_direct_set_trigger_or_state_without_fabricated_parameters(self):
        rule = {"controllers":["page"]}
        direct = 'void Next(){page.SetTrigger("Fire");} void Wrong(){other.SetTrigger("Fire");}'
        self.assertEqual(compile_methods(direct, rule, {"Next","Wrong"}, [GRAPH]),
                         {"Next":{"fields":[["Fire",True]]}})
        simple = """enum Spin{Still,SitDown}
        void Start(){ Begin(Spin.SitDown); } void Begin(Spin state){ body.Play(state.ToString(),0,0f); }"""
        self.assertEqual(compile_methods(simple, dict(RULE, enum="Spin", dispatch="Begin"), {"Start"}, [GRAPH]),
                         {"Start":{"fields":[],"state":"SitDown"}})

    def test_transient_renderer_visibility(self):
        source = "public void Flip(){left.enabled=false; right.enabled=true;}"
        self.assertEqual(visibility_methods(source, {"Flip","Miss"}, {"left","right"}),
                         {"Flip":{"left":False,"right":True}})
        with self.assertRaises(ValueError):
            visibility_methods(source.replace("true", "choose()"), {"Flip"}, {"left","right"})

    def test_string_event_payloads_are_states_not_executable_content(self):
        from unity_event_animators import payload_method
        parent = """void Page(string value){ holder.Show(value); }
        void DeactivateAllObject(){ holder.Deactivate(); }"""
        child = """void Show(string name) {
            if(!part.gameObject.activeSelf){part.gameObject.SetActive(value:true);}
            part.Play(name,0,0f);
        }
        void Deactivate(){part.gameObject.SetActive(value:false);}"""
        self.assertEqual(payload_method(parent,child,"holder","Page"), "part")
        for bad in (child.replace("part.Play","other.Play"),child.replace("value:false","value:true")):
            with self.assertRaises(ValueError):
                payload_method(parent,bad,"holder","Page")
        with self.assertRaises(ValueError):
            payload_method(parent.replace("holder.Deactivate();",""),child,"holder","Page")

    def test_exclusive_triggers_follow_the_integer_handler_and_its_reset_list(self):
        from unity_event_animators import trigger_plan
        source = """void SetValue(int value){
            Mode chosen=(Mode)value;
            switch(chosen){
                case Mode.None:return;
                case Mode.Fire:
                case Mode.Stop: Clear();body.SetTrigger(chosen.ToString());break;
            }
            body.SetInteger("Index",value);
            active=chosen;
        }
        void Clear(){body.ResetTrigger(Mode.Stop.ToString());body.ResetTrigger(Mode.Fire.ToString());}"""
        def parse(code):
            return trigger_plan(code,"SetValue","Mode","Index",{"10":"Fire","11":"Stop","12":"Direct"})
        self.assertEqual(parse(source), {"triggers":{"10":"Fire","11":"Stop"}, "resetTriggers":["Stop","Fire"]})
        for altered in (source.replace("Mode.Stop.ToString", "Mode.Other.ToString"),
                        source.replace("body.ResetTrigger(Mode.Stop.ToString());",""),
                        source.replace("body.SetInteger", "other.SetInteger"),
                        source.replace("chosen.ToString", "active.ToString"),
                        source.replace("Index","Other")):
            with self.assertRaises(ValueError):
                parse(altered)
