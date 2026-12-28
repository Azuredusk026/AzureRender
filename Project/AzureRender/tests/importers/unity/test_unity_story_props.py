"""Event controllers drive equipment overrides without changing owned skins."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))
from unity_story_props import event_rule, pulses, emission_color, emission_controller


EVENT = """
public override void OnStoryReady(ScenarioType type) {
    if (type != ScenarioType.Spring) { Deactivate(); }
}
public override void Activate() {
    _actor.Activate();
    _table.Activate();
    _wardrobe.TemporarilyRemove();
}
public async UniTaskVoid ShineFirst(float a, float b, float c) { _actor.Shine(a,b,c).Forget(); }
public async UniTaskVoid ShineLast(float a, float b, float c) { _table.Shine(a,b,c).Forget(); }
"""
WARDROBE = """
public void TemporarilyRemove() {
    if (Active) ChangeDecoration(Skin.None, isSave: false);
}
"""
READER = """
case CommandType.Light: { service.GetEvent().ShineFirst(a,b,c).Forget(); ReadNext(); break; }
case CommandType.Dim: { service.GetEvent().ShineLast(a,b,c).Forget(); ReadNext(); break; }
"""


class StoryPropsTest(unittest.TestCase):
    def test_pair_by_source_methods(self):
        self.assertEqual(event_rule(EVENT, WARDROBE, READER),
                         ("Spring", "None", {"Light": "_actor", "Dim": "_table"}))
        for args in ((EVENT, WARDROBE.replace("false", "true"), READER),
                     (EVENT, WARDROBE, READER.replace("ShineLast", "ShineFirst")),
                     (EVENT.replace("_actor.Activate();", ""), WARDROBE, READER)):
            with self.assertRaises(ValueError):
                event_rule(*args)

    def test_pulses_stay_attached_to_event(self):
        row = dict(op="Light", line=11, args=[".25", "1", ".3", ".2"])
        books = [dict(type="Spring", rows=[row])]
        self.assertEqual(pulses(books, "Spring", {"Light": "one"}),
                         [{"command": "Light", "line": 11, "delay": .25, "rise": 1., "hold": .3, "fall": .2}])
        with self.assertRaises(ValueError):
            pulses(books, "Summer", {"Light": "one"})
        with self.assertRaises(ValueError):
            pulses(books, "Spring", {"Light": "one", "Missing": "two"})
        row["args"][3] = "nan"
        with self.assertRaises(ValueError):
            pulses(books, "Spring", {"Light": "one"})

    def test_control_does_not_change_source_emission_or_transparency(self):
        original = {"surface": {"materials": [{"alphaMode": "BLEND", "emissiveFactor": [1, .5, .25],
                                                "extensions": {"KHR_materials_emissive_strength":
                                                               {"emissiveStrength": 2}, "other": {}}}]}}
        self.assertEqual(emission_color(original), [2, 1, .5])
        self.assertEqual(original["surface"]["materials"][0]["alphaMode"], "BLEND")
        self.assertEqual(original["surface"]["materials"][0]["emissiveFactor"], [1, .5, .25])

    def test_emission_is_owned_per_renderer_and_slot_and_reset_is_repeatable(self):
        from unity_equipment import reset_levels
        from types import SimpleNamespace
        from copy import deepcopy
        group = {"id": "hero", "materialSlots": {"left": "ice", "right": "ice"},
                 "components": {"azure.renderable": {"data": {"visible": True}}}}
        original = {"nodes": [group, dict(group, id="other")], "resources": []}
        levels = [deepcopy(original), deepcopy(original)]
        state = SimpleNamespace(levels=levels, nodes=[{v["id"]: v for v in level["nodes"]} for level in levels])
        a = emission_controller(state, "hero", "left", "ice")
        b = emission_controller(state, "hero", "right", "ice")
        self.assertNotEqual(a, b)
        for i, level in enumerate(levels):
            self.assertEqual(level["nodes"][:2], original["nodes"])
            self.assertEqual(state.nodes[i][a]["components"]["azure.material-emission"]["data"],
                             dict(slot="left", targetNode="hero", gain=0))
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            emission_controller(state, "hero", "left", "ice")
        with self.assertRaisesRegex(ValueError, "material"):
            emission_controller(state, "other", "right", "other")
        reset_levels(levels)
        reset_levels(levels)
        self.assertEqual(levels, [original, original])
