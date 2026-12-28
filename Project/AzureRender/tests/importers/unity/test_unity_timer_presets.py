"""Extract timer persistence from authored storage, UI, and independently named service data."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_timer_presets import contract, bind_inputs


SPEC = dict(properties={"loops":"Repeats", "work":"Focus", "rest":"Short"}, modes={"interval":"Down","elapsed":"Up"})


def sources():
    keys = SPEC["properties"].values()
    values = dict(Repeats=3,Focus=32,Short=7)
    store = "".join(f"[ES3Serializable]private int _{k};" for k in keys)
    store += "[ES3Serializable]public CountMode ActiveMode;"
    store += "public ClockData(){ActiveMode=CountMode.Up;"
    store += "".join(f"{k}=new ReactiveProperty<int>({values[k]});" for k in keys)
    store += "Saved=new List<Favorite>();for(int i=0;i<2;i++){Favorite row=new Favorite();Saved.Add(row);}}"
    store += "void SaveReady(){"+"".join(f"_{k}={k}.Value;" for k in keys)+"}"
    store += "void LoadSetup(){"+"".join(f"{k}.Value=_{k};" for k in keys)+"}"
    preset = "public Favorite(){Repeats=2;Focus=22;Short=4;}"
    service, player, editor = "", "", "title.OnEndEditAsObservable().Subscribe((string s)=>{slot.Name=s;Save();});"
    for k in keys:
        limit = 9 if k=="Repeats" else 120
        service += f"""void Set{k}(int amount){{if(IsActiveInput()){{
            if(amount>={limit}){{amount={limit};}}else if(amount<=1){{amount=1;}}
            db.ClockData.{k}.Value=amount;db.SaveClockData();}}}}"""
        player += f"clock.Set{k}(slot.{k});"
        editor += f"""field{k}.OnEndEditAsObservable().Subscribe((string s)=>{{
            if(!int.TryParse(s,out var v)||!IsInputRangeValid(v,{limit})){{field{k}.SetTextWithoutNotify(slot.{k}.ToString());}}
            else{{slot.{k}=v;Save();}}}});"""
    editor += "bool IsInputRangeValid(int value,int max,int min=1){return true;}"
    panel = "void Play(Favorite slot){"+player+"clock.Start();}"
    parent = """void Init(){switch(db.ClockData.ActiveMode){
        case CountMode.Up: a.Deactivate();b.Activate();break;
        case CountMode.Down:b.Deactivate();a.Activate();break;}}"""
    return dict(data=store,preset=preset,service=service,panel=panel,editor=editor,parent=parent,
                modes="public enum CountMode { Down=9, Up=14 }")


class TimerPresetTests(unittest.TestCase):
    def test_source_driven_limits_defaults_and_storage(self):
        plan=contract(sources(),SPEC)
        self.assertEqual(plan["modes"], {"interval":9,"elapsed":14})
        self.assertEqual(plan["defaultMode"],14)
        self.assertEqual(plan["controllers"],{"interval":"a","elapsed":"b"})
        self.assertEqual(plan["count"],2)
        self.assertEqual(plan["fields"]["work"],dict(min=1,max=120,value=32,preset=22,input="fieldFocus"))
        self.assertEqual(plan["name"],"title")

    def test_reject_incomplete_or_conflicting_source_setters(self):
        for k,old,new in [("data","_Focus=Focus","_Short=Focus"),("editor","v,120","v,99"),
                          ("panel","SetFocus(slot.Focus)","SetFocus(slot.Short)"),
                          ("data","i<2","i<0"),("data","CountMode.Up","CountMode.Missing"),
                          ("service","amount=120","amount=119"),("parent","b.Activate","a.Activate")]:
            scripts=sources()
            scripts[k]=scripts[k].replace(old,new)
            with self.subTest(key=k),self.assertRaises(ValueError):
                contract(scripts,SPEC)

    def test_validate_each_serialized_input_and_slot(self):
        plan=contract(sources(),SPEC)
        def field(i,limit):
            return dict(id=str(i),limit=limit,numeric=limit!=12)
        rows=[{"title":field(i,12),"fieldRepeats":field(i+1,1),
               "fieldShort":field(i+2,3),"fieldFocus":field(i+3,3)}for i in (10,20)]
        self.assertEqual(bind_inputs(plan,rows),{"loops":1,"rest":3,"work":3,"name":12})
        for altered in (rows[:1],rows*2,[rows[0],rows[0]],[rows[0],dict(rows[1],fieldFocus=field(23,2))]):
            with self.assertRaises(ValueError):
                bind_inputs(plan,altered)

    def test_group_lock_must_cover_both_services(self):
        base = sources()
        base["parent"] += ("void ActivateTimerSettingMenu(){bar.interactable=true;bar.blocksRaycasts=true;}"
                           "void DeactivateTimerSettingMenu(){bar.interactable=false;bar.blocksRaycasts=false;}")
        events = ("OnStartClock.Subscribe((Unit _)=>{p.DeactivateTimerSettingMenu();});"
                  "OnCompleteClock.Subscribe((Unit _)=>{p.ActivateTimerSettingMenu();});")
        base["service"] += events
        base["elapsed"] = events
        self.assertEqual(contract(base, SPEC)["group"], "bar")
        for role, old, new in (("elapsed", "Complete", "Empty"), ("parent", "bar.interactable=false", "a.interactable=false"),
                               ("service", "OnStartClock", "OnStopClock")):
            with self.subTest(role=role), self.assertRaises(ValueError):
                contract(dict(base, **{role: base[role].replace(old, new)}), SPEC)

    def test_bind_only_reciprocal_ui_switches(self):
        from unity_timer_presets import bind_switches
        view = dict(account={}, timers={"interval":{"controller":"i"}, "elapsed":{"controller":"e"},
                                        "storage":{"modes":{"interval":9, "elapsed":14}}},
                    switches=[dict(show=["tools","i"], hide=["e"]), dict(show=["e"], hide=["i","other"]),
                              dict(show=["one"], hide=["two"])])
        bind_switches(view)
        self.assertEqual([s.get("timerMode") for s in view["switches"]], [9,14,None])
        for bad in ([], [view["switches"][0]], view["switches"]*2,
                    [dict(show=["i"], hide=["e","i"]), view["switches"][1]]):
            with self.assertRaises(ValueError):
                bind_switches(dict(view, switches=bad))

    def test_generated_form_routes_all_fields_and_never_embeds_template_data(self):
        from types import SimpleNamespace
        from unity_timer_ui import preset_menu
        from unity_widgets import MenuWriter
        labels = {name: name for name in ("name","work","rest","loops","play","confirm","error")}
        canvas = SimpleNamespace(css=[], controls=[], options=dict(timers=dict(persistence=dict(labels=labels))),
                                 text=SimpleNamespace(bind=lambda key, caption: caption))
        entry = dict(id="unity-8", trigger="open", edit="e", items=[])
        writer = MenuWriter(canvas, set(), entry)
        storage = dict(panel=entry["id"], slots=["85","36"], lengths=dict(name=20,loops=2,work=3,rest=3))
        view = dict(timers=dict(storage=storage, interval=dict(idle="e",edit="open")))
        rml = preset_menu(writer,view,"&<")
        self.assertIn("&amp;&lt;",rml)
        self.assertIn('style="display:none"',rml)
        self.assertEqual(rml.count('data-action-on-blur="ui.click:unity-8-blur"'),8)
        self.assertEqual(rml.count('maxlength="20"'),2)
        self.assertEqual(rml.count('maxlength="3"'),4)
        self.assertEqual([row["value"] for row in entry["items"] if row["op"]=="start"],[1,2])
        self.assertEqual(sum(row["kind"]=="input" and row["action"]=="ui.click:unity-8-blur"
                             for row in canvas.controls),8)
        self.assertLess(rml.index("85-name"),rml.index("36-name"))
        entry["trigger"]="unrelated"
        with self.assertRaises(ValueError):
            preset_menu(writer,view,"")
