import unittest

from tools.npr_room.compile_room_body_states import compile_body_states


def clip(index, duration, loop):
    return {"clipIndex": index, "seconds": duration, "loop": loop,
            "source": f"Assets/AnimationClip/{index}.anim", "sourceSHA256": str(index) * 64}


def edge(target, conditions):
    return {"m_DstState": {"fileID": target}, "m_DstStateMachine": {"fileID": 0},
            "m_Conditions": conditions, "m_IsExit": 0, "m_Mute": 0, "m_Solo": 0,
            "m_InterruptionSource": 0, "m_HasExitTime": 1, "m_HasFixedDuration": 1,
            "m_ExitTime": .5, "m_TransitionDuration": .2, "m_TransitionOffset": .25}


class BodyReferenceStates(unittest.TestCase):
    def test_binds_distinct_source_ids_and_preserves_source_conditions(self):
        clips = {1: clip(1, 2, False), 2: clip(2, 3, True)}
        rows = [{"id": "8", "path": "Root/First/Same name", "clipReference": "first", "mountedClips": [clips[1]]},
                {"id": "9", "path": "Root/Second/Same name", "clipReference": "second", "mountedClips": [clips[2]]},
                {"id": "10", "path": "Root/Pending", "clipReference": "later", "mountedClips": []}]
        condition = {"m_ConditionEvent": "Selection", "m_ConditionMode": 6, "m_EventTreshold": 9}
        states = {"8": {"m_Speed": 1, "m_Motion": {"guid": "first"}, "m_Transitions": [{"fileID": 14}, {"fileID": 15}]},
                  "9": {"m_Speed": 1, "m_Motion": {"guid": "second"}, "m_Transitions": []},
                  "10": {"m_Speed": 1, "m_Motion": {"guid": "later"}, "m_Transitions": []}}
        controller = {"states": states, "stateTransitions": {"14": edge(9, []), "15": edge(9, [condition])}}
        old = {"schemaVersion": 1, "initial": "idle", "states": [{"name": "idle", "clip": 0}], "transitions": []}
        graph, receipt = compile_body_states(old, controller, rows, clips)
        self.assertEqual(len(old["states"]), 1)
        self.assertEqual([s["name"] for s in graph["states"]], ["idle", "room-body-state-8", "room-body-state-9"])
        self.assertEqual(graph["timeline"], [{"from": "room-body-state-8", "to": "room-body-state-9",
            "afterSeconds": 1, "blendSeconds": .2, "startSeconds": .75, "publishState": True}])
        self.assertEqual(receipt["8"]["sourceTransitions"][1]["source"]["m_Conditions"], [condition])
        self.assertEqual(receipt["8"]["sourceTransitions"][1]["status"], "source-conditions")
        self.assertEqual(receipt["10"]["status"], "clip-pending")


if __name__ == "__main__":
    unittest.main()
