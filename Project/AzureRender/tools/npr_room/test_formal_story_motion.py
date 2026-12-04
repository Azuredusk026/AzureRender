"""Exercise formal story motion binding with a small synthetic controller."""

import unittest

from tools.npr_room.formal_story_motion_graph import project_motion_branches, trigger_methods


def make_edge(field, mode, threshold, target):
    return {"m_Conditions": [{"m_ConditionEvent": field, "m_ConditionMode": mode,
                              "m_EventTreshold": threshold}],
            "m_Mute": 0, "m_Solo": 0, "m_IsExit": 0, "m_DstStateMachine": {"fileID": 0},
            "m_DstState": {"fileID": target}, "m_InterruptionSource": 0,
            "m_CanTransitionToSelf": 0, "m_HasExitTime": 0, "m_HasFixedDuration": 1,
            "m_ExitTime": .875, "m_TransitionDuration": .25, "m_TransitionOffset": .1}


class FormalStoryMotionTest(unittest.TestCase):
    def test_unnamed_motion_uses_its_authored_integer_condition(self):
        native = {"states": [{"name": "s1", "clip": 1}, {"name": "s2", "clip": 2}],
                  "signals": [], "branches": []}
        controller = {"layers": [{"m_Name": "Base Layer", "m_StateMachine": {"fileID": 10}}],
                      "machines": {"10": {"m_Name": "Root", "m_ChildStates": [
                          {"m_State": {"fileID": 1}}, {"m_State": {"fileID": 2}}],
                          "m_ChildStateMachines": [], "m_AnyStateTransitions": []}},
                      "states": {"1": {"m_Transitions": [{"fileID": 12}]}, "2": {"m_Transitions": []}},
                      "stateTransitions": {"12": make_edge("MotionType", 6, 90, 2)},
                      "entryAndMachineTransitions": {}, "parameters": [{"m_Name": "MotionType", "m_Type": 3}]}
        source = {"layers": {"Base Layer": [
            {"id": str(index), "bodyNativeAssembly": {"status": "mounted", "nativeState": f"s{index}",
                                                       "clipIndex": index}}
            for index in (1, 2)
        ]}}
        numbers = {"90": {"enum": None, "documentedStates": []}}
        clips = {"1": {"seconds": 3}, "2": {"seconds": 2}}
        graph, routes, unresolved = project_motion_branches(native, source, controller, clips, numbers, set())
        self.assertEqual(unresolved, [])
        self.assertIsNone(routes["90"]["entry"])
        self.assertEqual(graph["branches"], [{"from": "s1", "to": "s2", "signals": ["story-motion-90"],
                                              "afterSeconds": 0, "blendSeconds": .25, "startSeconds": .2,
                                              "once": False}])
        self.assertEqual(native["branches"], [])

    def test_trigger_list_stops_at_the_source_trigger_call(self):
        sample = """public void ChangeHeroineAnimationForInteger(int value) {
           switch (value) {
           case AnimationType.NotChange: return;
           case AnimationType.Wave: _animator.SetTrigger(value.ToString()); break;
           case AnimationType.Move: break;
           }
        }"""
        self.assertEqual(trigger_methods(sample), {"Wave"})


if __name__ == "__main__":
    unittest.main()
