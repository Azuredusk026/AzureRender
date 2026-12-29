"""Compile candidate lists, enum-based dispatch and minute budgets from unrelated examples."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_activity_cycle import candidates, registration, desk_paths, durations, route


class ActivityCycle(unittest.TestCase):
    def test_lists_require_shuffle_and_unique_values(self):
        script="""void Fill(){steps=new List<Actor.ActionStateType>{
            Actor.ActionStateType.Sleep,Actor.ActionStateType.Listen};
            ShuffleUtils.Shuffle(steps);}"""
        self.assertEqual(candidates(script,"Fill"),["Sleep","Listen"])
        for bad in ("Listen","Shuffle(steps)","Actor.ActionStateType.Sleep"):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                candidates(script.replace(bad,"Sleep"),"Fill")

    def test_dispatch_uses_enum_values_and_the_registered_component(self):
        script="""enum ActionStateType { Listen=33, Plant=97 }
            private Believer _reader;
            private Gardener _dig;
            void F(){_actionStateMachine.Add(_reader);_actionStateMachine.AddAnyTransition<Believer>(33);
              _actionStateMachine.Add(_dig);_actionStateMachine.AddAnyTransition<Gardener>(97);}"""
        self.assertEqual(registration(script),{"Listen":("_reader","Believer"),"Plant":("_dig","Gardener")})
        for a,b in (("(33)","(97)"),("<Believer>","<Gardener>"),("(97)","(96)")):
            with self.assertRaises(ValueError):
                registration(script.replace(a,b))

    def test_duration_preserves_source_units_and_endpoints(self):
        script="""switch(_currentBreak){case Actor.ActionStateType.Hike:
            a=Low;b=High;break;case Actor.ActionStateType.Eat:a=L;b=H;break;}
            _changeBreakTimeMinutes=UnityEngine.Random.Range(a,b);"""
        fields=dict(Low=".125",High="2",L="1",H="1")
        self.assertEqual(durations(script,fields),{"Hike":[7.5,120],"Eat":[60,60]})
        for bad in (dict(Low="nan"),dict(L="2"),dict(L="-1")):
            with self.assertRaises(ValueError):
                durations(script,dict(fields,**bad))
        with self.assertRaises(ValueError):
            durations(script.replace("a=L","q=L"),fields)

    def test_every_ordered_change_has_a_real_transition(self):
        text="""switch(_currentWork){
            case Actor.ActionStateType.A:switch(_nextWork){
              case Actor.ActionStateType.B:next=Actor.ActionStateType.Left;break;}break;
            case Actor.ActionStateType.B:switch(_nextWork){
              case Actor.ActionStateType.A:next=Actor.ActionStateType.Right;break;}break;}"""
        self.assertEqual(desk_paths(text,["B","A"]),{"B":{"A":"Right"},"A":{"B":"Left"}})
        for bad in (text.replace("Right","Left"),text.replace(".B:","._:"),text.replace(".A:",".B:")):
            with self.assertRaises(ValueError):
                desk_paths(bad,["A","B"])

    def test_guarded_paths_resolve_the_loop_and_stop_at_external_states(self):
        graph=dict(transitions=[{"from":"home","to":"alt","conditions":[
            dict(parameter="id",op=">",value=6),dict(parameter="id",op="<",value=9)]},
            {"from":"home","to":"error","conditions":[dict(parameter="other",op="==",value=8)]},
            {"from":"alt","to":"entry","conditions":[dict(parameter="id",op="==",value=8)]}],
            timeline=[{"from":"entry","to":"loop"}],
            states=[{"name":"loop","loop":True}])
        self.assertEqual(route(graph,"home","id",8),["alt","entry","loop"])
        with self.assertRaises(ValueError):
            route(graph,"home","id",6)
        graph["timeline"][0]["to"]="home"
        with self.assertRaises(ValueError):
            route(graph,"home","id",8)

    def test_disabled_switch_or_wrong_clip_does_not_match_single_entry(self):
        from unity_activity_cycle import transition
        from types import SimpleNamespace
        text = """
          void OnEnter(State prev) {base.Owner.HeroineService.ChangeAnimation(HeroineService.AnimationType.ToPc);}
          void Wait(){WaitWithTimeout(()=>base.Owner.HeroineService.IsEndAnimation(
              HeroineService.AnimationType.ToPc.ToString()),17f,token);}
        """
        mock = SimpleNamespace(motion=lambda key: dict(name=key))
        self.assertEqual(transition(text,mock),dict(name="ToPc",timeout=17))
        for bad in (text.replace("17f","0f"),text.replace("ToPc.ToString","Other.ToString")):
            with self.assertRaises(ValueError):
                transition(bad,mock)
