"""Exercise shared-mesh morph isolation, temporary substitutions and authored shine."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_equipment import EquipmentRig
from unity_mesh import Model


def commit_pair(*, target=1, extra=3, native=True):
    data = Model().data
    data["nodes"] = [dict(name="root", children=[1, 2, 3, 4]), dict(name="hair", mesh=0),
                     dict(name="cap", mesh=1), dict(name="crown", mesh=2), dict(name="other", mesh=3)]
    data["meshes"] = [dict(weights=[0., 0., .35]), {}, {}, {}]
    data["animations"], data["buffers"] = [], []
    graph = dict(graphLayers=[dict(id=str(k)) for k in range(4)], parameters=[])
    rig = EquipmentRig(dict(model=data, graph=graph), None)
    rig.axes = {4: dict(slot=4, initial=0, choices=[[], [2]],
                        shape=dict(node=1, target=0, values=[0., 1.])),
                5: dict(slot=5, initial=0, choices=[[], [extra]],
                        shape=dict(node=1, target=target, values=[0., .7])),
                6: dict(slot=6, initial=0, choices=[[], [4]])}
    plans = rig.commit("body", visibility_sets=native)
    return plans, graph["graphLayers"], data


class CalendarProps(unittest.TestCase):
    def test_independent_masks_keep_the_other_hair_target(self):
        plans, layers, data = commit_pair()
        self.assertEqual(len(layers), 7)
        self.assertEqual(sorted(k for p in plans for k in p["axes"]), [4, 5, 6])
        self.assertEqual([r["targets"] for group in layers for r in group.get("morphChannels", [])],
                         [[0], [1]])
        self.assertAlmostEqual(data["nodes"][1]["weights"][2], .35)
        self.assertEqual(layers[4]["visibilitySets"][0]["choices"], [[], [4]])
        self.assertNotEqual(layers[5]["id"], layers[6]["id"])

    def test_observe_masked_keys_and_hidden_ancestors(self):
        from calendar_prop_evidence import rig_report
        plans, layers, model = commit_pair()
        model["meshes"][0]["extras"] = {"targetNames": ["a", "b", "c"]}
        report = rig_report(plans, {"graphLayers": layers}, model)
        self.assertEqual(report["selectors"], 1)
        self.assertEqual(report["joints"], 3)
        self.assertEqual(sorted(s["name"] for s in report["masks"].values()), ["a", "b"])
        model["nodes"][0]["extensions"] = {"AZURE_node_opacity": {"opacity": 0}}
        with self.assertRaisesRegex(ValueError, "hidden ancestor"):
            rig_report(plans, {"graphLayers": layers}, model)

    def test_duplicate_morph_and_mesh_ownership_remain_rejected_across_passes(self):
        for kw in (dict(target=0), dict(extra=2), dict(extra=4), dict(native=False)):
            with self.subTest(kw=kw), self.assertRaises(ValueError):
                commit_pair(**kw)

    def test_resolve_temporary_switch_through_wardrobe_call(self):
        from unity_calendar_props import property_rule
        source = """
        void Setup(){shape=hair.sharedMesh.GetBlendShapeIndex("Style.One");}
        void Activate(){
            w.Seasonal();
            crown.gameObject.SetActive(value:true);
            room.gameObject.SetActive(value:true);
            hair.SetBlendShapeWeight(shape,85f);
        }
        void Deactivate(){
            crown.gameObject.SetActive(value:false);
            room.gameObject.SetActive(value:false);
            hair.SetBlendShapeWeight(shape,5f);
        }
        void OnStoryReady(ScenarioType t){Deactivate();}
        void OnStoryTidying(){Activate();}
        """
        wardrobe = """
        void Seasonal(){if(S.Data.CurrentType.Value==LimitedTimeEventType.Carnival){Replace();}}
        void Replace(){if(src.GetSkinsByModel(Model.Sport).Any(condition)){ChangeDecoration(Skin.Plain,isSave:false);}}
        """
        got = property_rule(source, wardrobe, "Carnival")
        self.assertEqual(got, dict(objects=["crown", "room"], renderer="hair", morph="Style.One",
                                   values=[.05, .85], model="Sport", skin="Plain"))
        for bad in ("isSave:true", "true"):
            with self.assertRaises(ValueError):
                property_rule(source, wardrobe.replace("isSave:false", bad), "Carnival")
        for bad in ("room.gameObject.SetActive(value:true)", "hair.SetBlendShapeWeight(shape,85f)"):
            with self.assertRaises(ValueError):
                property_rule(source.replace(bad, ""), wardrobe, "Carnival")

    def test_loop_and_delayed_start_use_independent_clocks(self):
        from unity_calendar_props import loop_rule
        source = """
        if(!p.PlayedScenarioGroupIDs.Contains("festival")){StartSoon().Forget();}
        async UniTaskVoid StartSoon(){
            await UniTask.Delay(TimeSpan.FromSeconds(1.25));
            glasses.StartHeroineSunglassesShineLoop();
        }"""
        sequence = """
        _state.OnStartWantTalk.Subscribe((Unit _)=>{StartHeroineSunglassesShineLoop();});
        _state.OnEndWantTalk.Subscribe((Unit _)=>{StopHeroineSunglassesShineLoop(isImmediate:false);});
        while(run){await lens.Shine(1f,2.25f,3f,token);if(!run){break;}
        await UniTask.Delay(TimeSpan.FromSeconds(5.0),ignoreTimeScale:false,PlayerLoopTiming.Update,token);}
        """
        self.assertEqual(loop_rule(source, sequence, "festival", "glasses"),
                         dict(delay=1.25, rise=1., hold=2.25, fall=3., interval=5.))
        with self.assertRaises(ValueError):
            loop_rule(source, sequence.replace("2.25f", "-2.25f"), "festival", "glasses")
