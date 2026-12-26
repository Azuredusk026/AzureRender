"""Verify transition lowering independently from glTF curve serialization."""
from pathlib import Path
import shutil
import tempfile
import unittest

from test_unity_import import HERE, compile_project, read, values


class ControllerTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        shutil.copytree(HERE / "fixture", self.root / "source")
        self.path = self.root / "source/Assets/Indicator.controller"
        self.text = self.path.read_text(encoding="utf-8")

    def compile(self):
        self.path.write_text(self.text, encoding="utf-8")
        report = compile_project(self.root / "source", "Assets/Mechanism.unity", self.root / "out", strict=True)
        graph = read(self.root / "out/assets/motion-51.json")
        return graph, report["controllerCoverage"][0]

    def test_conditional_entry_nested_exit_and_source_counts(self):
        self.text = self.text.replace("  - m_State:\n      fileID: 112", """  m_ChildStateMachines:
  - m_StateMachine: {fileID: 102}
  m_StateMachineTransitions:
  - first: {fileID: 102}
    second: [{fileID: 122}]
  m_EntryTransitions: [{fileID: 123}]""")
        self.text = self.text.replace("  m_Transitions: []", "  m_Transitions: [{fileID: 121}]")
        self.text += """--- !u!1107 &102
AnimatorStateMachine:
  m_Name: Gate
  m_DefaultState: {fileID: 112}
  m_ChildStates: [{m_State: {fileID: 112}}]
--- !u!1101 &121
AnimatorStateTransition:
  m_IsExit: 1
  m_HasExitTime: 1
  m_ExitTime: 1
--- !u!1109 &122
AnimatorTransition:
  m_DstState: {fileID: 111}
--- !u!1109 &123
AnimatorTransition:
  m_Conditions: [{m_ConditionMode: 1, m_ConditionEvent: lift}]
  m_DstStateMachine: {fileID: 102}
"""
        graph, coverage = self.compile()
        self.assertEqual(graph["timeline"][0]["from"], "Gate/lift")
        self.assertEqual(graph["timeline"][0]["to"], "hold")
        choices = [t for t in graph["transitions"] if t["from"] == graph["initial"]]
        self.assertEqual([t["to"] for t in choices], ["Gate/lift", "hold"])
        self.assertEqual(choices[0]["conditions"], [{"parameter": "lift", "op": "==", "value": True}])
        self.assertEqual(coverage["states"]["compiled"], 2)
        self.assertEqual(coverage["stateTransitions"], {"compiled": 2, "total": 2})
        self.assertEqual(coverage["machineTransitions"], {"compiled": 2, "total": 2})
        self.assertEqual(len(coverage["layers"]), 5)
        self.assertEqual(coverage["clips"]["bound"], 2)

    def test_motionless_state_is_a_real_state_not_missing_guid(self):
        self.text = self.text.replace("    fileID: 7400000\n    guid: 2959e2a73c6151d9a3e06914b6a49475",
                                      "    fileID: 0")
        graph, coverage = self.compile()
        self.assertEqual([s["name"] for s in graph["states"]], ["hold", "lift"])
        self.assertEqual(coverage["states"]["withoutMotion"], 1)
        self.assertEqual(coverage["clips"]["total"], 1)

    def test_any_state_does_not_multiply_source_coverage(self):
        self.text = self.text.replace("  m_ChildStates:", "  m_AnyStateTransitions: [{fileID: 120}]\n  m_ChildStates:")
        self.text = self.text.replace("  m_Transitions:\n  - fileID: 120", "  m_Transitions: []")
        self.text = self.text.replace("  m_HasFixedDuration:", "  m_CanTransitionToSelf: 1\n  m_HasFixedDuration:")
        graph, coverage = self.compile()
        self.assertEqual(coverage["stateTransitions"], {"compiled": 1, "total": 1})
        edges = graph["transitions"]
        self.assertTrue(all(edge["to"] != edge["from"] for edge in edges))
        restart = next(edge for edge in edges if edge["from"] == "lift")
        states = {s["name"]: s["clip"] for s in graph["states"]}
        self.assertEqual(states[restart["to"]], states["lift"])

    def test_speed_retimes_keys_events_and_competing_timed_edges(self):
        self.text = self.text.replace("  m_Speed: 1", "  m_Speed: 0.5", 1)
        self.text = self.text.replace("  - fileID: 120", "  - fileID: 120\n  - fileID: 121")
        self.text = self.text.split("  m_HasExitTime: 0")[0] + """  m_HasExitTime: 1
  m_ExitTime: 0.75
--- !u!1101 &121
AnimatorStateTransition:
  m_DstState: {fileID: 112}
  m_HasExitTime: 1
  m_ExitTime: 0.5
"""
        graph, coverage = self.compile()
        self.assertEqual(coverage["stateTransitions"]["compiled"], 2)
        self.assertCountEqual([row["afterSeconds"] for row in graph["transitions"]], [1., 1.5])
        gltf = read(self.root / "out/assets/mesh-51.gltf")
        sampler = gltf["animations"][0]["samplers"][0]
        self.assertEqual(values(gltf, sampler["input"])[-1, 0], 2.)
        event = graph["eventTracks"][0]["events"][0]
        self.assertEqual(event["seconds"], 2 * event["sourceSeconds"])
