import unittest

from tools.npr_room.room_condition_gates import compile_room_gates, condition_rules
from tools.npr_room.room_seat_support import vertical_heights


class LogicalGateTests(unittest.TestCase):
    def test_source_gate_routes_by_signal_without_assigning_clip(self):
        def condition(name, mode, value=0):
            return {"m_ConditionEvent": name, "m_ConditionMode": mode, "m_EventTreshold": value}

        def edge(target, conditions, *, machine=0):
            return {"m_DstState": {"fileID": target}, "m_DstStateMachine": {"fileID": machine},
                    "m_IsExit": 0, "m_Mute": 0, "m_Solo": 0, "m_HasExitTime": 0,
                    "m_HasFixedDuration": 1, "m_InterruptionSource": 0, "m_TransitionOffset": 0,
                    "m_TransitionDuration": .25, "m_Conditions": conditions}

        graph = {"schemaVersion": 3, "states": [{"name": "idle", "clip": 0},
                   {"name": "room-body-state-2", "clip": 1}], "timeline": [], "transitions": []}
        controller = {
            "layers": [{"m_Name": "Base Layer", "m_StateMachine": {"fileID": 12}}],
            "machines": {
                "12": {"m_DefaultState": {"fileID": 2}, "m_AnyStateTransitions": [{"fileID": 101}],
                       "m_EntryTransitions": [{"fileID": 102}]},
                "13": {"m_DefaultState": {"fileID": 1}, "m_EntryTransitions": []},
            },
            "parameters": [{"m_Name": "Pause", "m_Type": 4}, {"m_Name": "Index", "m_Type": 3}],
            "states": {
                "1": {"m_Motion": {"fileID": 0}, "m_StateMachineBehaviours": [],
                      "m_Transitions": [{"fileID": 103}]},
                "2": {"m_Motion": {"fileID": 7400000}, "m_Transitions": []},
            },
            "stateTransitions": {"101": edge(1, [condition("Pause", 1)]),
                                 "103": edge(2, [condition("Pause", 2)])},
            "entryAndMachineTransitions": {"102": edge(0, [condition("Index", 6, 7)], machine=13)},
        }
        rows = [{"id": "1", "clipReference": None, "bodyNativeAssembly": {"status": "source-motion-unbound"}},
                {"id": "2", "clipReference": "source", "bodyNativeAssembly": {
                    "status": "mounted", "nativeState": "room-body-state-2", "clipIndex": 1}}]
        output, gates = compile_room_gates(graph, controller, rows, {1: {"seconds": 2}})
        self.assertEqual(output["states"], graph["states"])
        self.assertEqual(output["branches"], [{
            "from": "idle", "to": "room-body-state-2", "signals": ["room-body-gate-exit-103"],
            "once": True, "blendSeconds": .25, "afterSeconds": 0, "startSeconds": 0,
        }])
        self.assertEqual(gates["1"]["arrivals"], [
            {"id": "101", "kind": "any", "conditions": [{"field": "Pause", "operation": "true"}]},
            {"id": "102", "kind": "entry", "conditions": [{"field": "Index", "operation": "eq", "value": 7}]},
        ])

    def test_fractional_threshold_for_integer_parameter_is_rejected(self):
        edge = {"m_Conditions": [{"m_ConditionEvent": "Index", "m_ConditionMode": 6, "m_EventTreshold": 1.5}]}
        with self.assertRaisesRegex(ValueError, "Fractional integer threshold"):
            condition_rules(edge, {"Index": {"m_Type": 3}})

    def test_support_height_interpolates_the_actual_triangles(self):
        import numpy as np
        points = np.asarray([[(0, 1, 0), (1, 2, 0), (0, 1, 1)]], dtype=float)
        positions = np.asarray([(0.25, 2, 0.25), (1.1, 2, 1.1)])
        self.assertEqual(vertical_heights(points, np.eye(4).flatten(), positions, (0, 3)), [1.25, None])
