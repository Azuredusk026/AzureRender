"""Animator event bindings, input zones and enum-driven phase selectors."""
from pathlib import Path
import sys
import unittest

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"))
from unity_interaction import project_box, sample_joint
from unity_mesh import Model


class ActorProjection(unittest.TestCase):
    def test_a_perspective_view_clips_a_box_to_the_viewport(self):
        matrix = np.eye(4)
        matrix[:3, 3] = [1.5, 0., -2.]
        area = project_box(matrix, [0, 0, 0], [2, 2, 1], 90, 1, .1)
        np.testing.assert_allclose(area, [.6, 1/6, .4, 2/3])
        matrix[2, 3] = 2
        with self.assertRaisesRegex(ValueError, "behind"):
            project_box(matrix, [0, 0, 0], [1, 1, 1], 90, 1, .1)

    def test_collider_moves_with_the_imported_pose_not_the_bind_pose(self):
        model = Model()
        model.data["nodes"] = [{"name": "root", "children": [1]}, {"name": "body", "children": [2]},
                               {"name": "hit", "translation": [0, 1, 0]}]
        anim = {"channels": [{"target": {"node": 1, "path": "translation"}, "sampler": 0}],
                "samplers": [{"input": model.accessor([0., 1.], "SCALAR"),
                              "output": model.accessor([[0., .5, -4], [0., 1., -4]], "VEC3")}]}
        world = sample_joint(Path("."), model.finish(), anim, 2)
        np.testing.assert_allclose(world[:3, 3], [0., 1.5, -4.])


class ActorMotions(unittest.TestCase):
    def fixture(self):
        from unity_actor import MotionTable
        model = {"accessors": [{"max": [1.]}, {"max": [3.5]}],
                 "animations": [{"samplers": [{"input": 0}, {"input": 1}]}]}
        graph = {"states": [{"name": "Base/Read", "clip": 0}, {"name": "Write", "clip": 0},
                            {"name": "Idle", "clip": 0}, {"name": "Intro/Idle", "clip": 0}],
                 "parameters": [{"name": "Turn", "type": "trigger"}, {"name": "Mode", "type": "int"}]}
        return MotionTable(model, graph, {17: "Write", 33: "Read", 42: "Turn", 58: "Hello"})

    def test_symbolic_roles_use_the_enum_and_longest_curve(self):
        table = self.fixture()
        self.assertEqual(table.motion("Read"), {"state": "Base/Read", "value": 33, "duration": 3.5})
        self.assertEqual(table.motion("Hello", "Idle")["state"], "Idle")
        self.assertEqual(table.gesture("Turn", {"BaseDelaySecondsMin": 2, "BaseDelaySecondsMax": 5,
                                                "PageInvalidSeconds": 10}, "Page"),
                         {"trigger": "Turn", "value": 42, "delay": 3.5, "cooldown": 10})
        self.assertEqual(table.triggers(), {"42": "Turn"})

    def test_story_pose_uses_one_matching_integer_edge_only_for_unresolved_cues(self):
        table = self.fixture()

        def edge(target, op="==", body=7, parameter="Mode"):
            return {"to": target, "conditions": [dict(parameter=parameter, op=op, value=body)]}
        table.graph["transitions"] = [edge("Write"), edge("Write"), edge("Idle", "!="),
                                      edge("Idle", parameter="Other"), edge("Idle", body=33),
                                      edge("Idle", body=9), edge("@entry/12", body=88)]
        named = {"33": "Base/Read"}
        books = [{"rows": [dict(op="Text", body=33), dict(op="ChangeMotion", body=7),
                           dict(op="Text", body=-1), dict(op="WaitForSeconds", body=9)]}]
        self.assertEqual(table.story_entries(named, "Mode", books), {"33": "Base/Read", "7": "Write"})
        self.assertEqual(named, {"33": "Base/Read"})
        with self.assertRaises(ValueError):
            table.story_entries(named, "Mode", [{"rows": [dict(op="VoiceText", body=88)]}])
        table.graph["transitions"].append(edge("Idle"))
        with self.assertRaises(ValueError):
            table.story_entries(named, "Mode", books)

    def test_bad_source_reference_and_delay_fail_before_mount(self):
        table = self.fixture()
        with self.assertRaisesRegex(ValueError, "motion"):
            table.motion("Typo")
        with self.assertRaisesRegex(ValueError, "state"):
            table.motion("Hello")
        with self.assertRaisesRegex(ValueError, "delay"):
            table.gesture("Turn", {"BaseDelaySecondsMin": 8, "BaseDelaySecondsMax": 1,
                                   "PageInvalidSeconds": 0}, "Page")
        with self.assertRaisesRegex(ValueError, "trigger"):
            table.gesture("Read", {}, "Page")


class ActorEventTests(unittest.TestCase):
    def test_source_effects_and_desk_parameters_are_joined_by_name(self):
        from unity_actor import event_actions
        events = ("PlayPutNote", "Page", "RubbingClothes3", "FromA", "ChairSit", "NoEffect")
        actions = event_actions(events, ["PutNote", "Flip", "RubbingClothes_3"], {"Page": "Flip"}, [
            ({"nodes": ["a", "b"], "parameter": "Move"}, {11: "FromA"}, "", set()),
            ({"nodes": ["c"], "parameter": "Seat"}, {25: "Sit"}, "Chair", {"Sit"})])
        self.assertEqual(actions["Page"], {"effect": "Flip"})
        self.assertEqual(actions["RubbingClothes3"]["effect"], "RubbingClothes_3")
        self.assertEqual(actions["PlayPutNote"]["effect"], "PutNote")
        self.assertEqual(actions["FromA"]["group"], {"nodes": ["a", "b"], "parameter": "Move", "value": 11})
        self.assertEqual(actions["ChairSit"]["group"]["state"], "Sit")
        self.assertNotIn("NoEffect", actions)

    def test_invalid_effect_alias_is_diagnostic(self):
        from unity_actor import event_actions
        with self.assertRaisesRegex(ValueError, "effect"):
            event_actions(["Flip"], ["Page"], {"Flip": "Wrong"}, [])

    def test_pose_regions_never_become_opaque(self):
        from unity_actor import action_styles
        css = action_styles("unity-actor", {"work": [0., .125, .75, .436],
                                             "rest": [.5, .25, .5, .5]})
        self.assertIn("background-color:transparent", css)
        self.assertIn("left:50%", css)
        self.assertIn("#unity-actor.work{left:0%", css)
        self.assertIn("height:43.6%", css)


class ActorCanvas(unittest.TestCase):
    def test_actor_layer_is_bound_after_equipment_and_drawn_below_buttons(self):
        from contextlib import ExitStack
        from types import SimpleNamespace as Object
        from unittest.mock import patch
        import unity_ui_actions as ui
        options = {"director": {"layer": "Volumes"}, "mixerGraph": {"voice": "r"},
                   "menus": [{"trigger": "open", "source": "gear", "form": "equipment", "title": "gear"}]}
        root = Object(options=options, objects={"gear": Object(data={"m_Name": "Gear"})},
                      controls=[{"id": "unity-open", "kind": "button"}],
                      text=Object(bind=lambda key, label: label), css=[], layout=Object(extent=[1280, 720]))

        def menu(writer, view, title):
            view["inventory"]["skins"] = {"x": "asset"}
            return "<div>catalog</div>"

        with ExitStack() as stack:
            for func in ("bind_music", "bind_panels", "bind_catalog", "assemble_preferences", "desk_options"):
                stack.enter_context(patch.object(ui, func))
            stack.enter_context(patch.object(ui, "bind_timers",
                                            lambda canvas, view, *_: view.update(timers={})))
            stack.enter_context(patch.object(ui, "bind_inventory", lambda canvas, view: view.update(inventory={})))
            stack.enter_context(patch.object(ui, "equipment_menu", menu))
            markup, _ = ui.compile_menus(root, None, "test")
        self.assertEqual(markup, "<div>catalog</div>")
        self.assertIn('data-action="ui.click:unity-actor"', root.underlay)
        self.assertEqual(root.controls[-1]["source"], "Volumes")


class VoiceWeight(unittest.TestCase):
    def test_only_the_declared_talk_layer_uses_the_mouth_weight(self):
        from unity_actor import mouth_control
        graph = {"parameters": [{"name": "Active", "type": "bool"}], "graphLayers": [
            {"id": "Face"}, {"id": "Mouth", "graph": {"transitions": [{"conditions": [{"parameter": "Active"}]}]}}]}
        name = mouth_control(graph, "Active")
        self.assertEqual(name, "MouthWeight")
        self.assertNotIn("weightParameter", graph["graphLayers"][0])
        self.assertEqual(graph["graphLayers"][1]["weightParameter"], name)
        self.assertEqual(graph["parameters"][-1], {"name": name, "type": "float", "default": 0.})
        with self.assertRaisesRegex(ValueError, "mouth"):
            mouth_control(graph, "Active")


class CueTiming(unittest.TestCase):
    def test_configured_ease_and_authored_motion_duration(self):
        from unity_stage_objects import cue_timing
        from types import SimpleNamespace as Stub
        source = Stub(assets=Path(__file__).resolve().parent, root=Path(__file__).resolve().parent)
        source.objects = lambda _: {"1": Stub(kind="MonoBehaviour", data={"defaultEaseType": "6"})}
        path = next((source.assets / "fixture/Assets").rglob("*.asset"))
        config = {"tweenSettings": path.relative_to(source.root).as_posix()}
        table = Stub(ids={"Rest": 7}, motion=lambda _: {"duration": 8.5})
        row = dict(op="ChangeMotion", body=7, ease=2, args=[".5", "-1"])
        chapters = [{"rows": [row]}]
        result = cue_timing(source, table, chapters, config)
        self.assertEqual(result, {"defaultEase": 6, "motionSeconds": {"7": 8.5}})
        for field, value in (("body", 70), ("ease", 199), ("args", [0, -3])):
            with self.assertRaises(ValueError):
                cue_timing(source, table, [{"rows": [dict(row, **{field: value})]}], config)
