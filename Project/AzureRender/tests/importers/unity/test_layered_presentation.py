"""Run two independently skinned outputs of the public Animator through the native runtime."""
import argparse
from pathlib import Path
import subprocess
import tempfile
import unittest

from test_unity_rigs import RigFixture, read, write_unity


def layered_rig(root, parameter="LookScale"):
    rig = RigFixture(root)
    # The base runs in seconds. Both overrides and both additive layers scrub
    # the same Hold clip independently of its base clock.
    rig.hold["m_PositionCurves"] = [{"path": "Hinge", "curve": {"m_Curve": [
        {"time": t, "value": {"x": 0, "y": t, "z": 0}, "inSlope": {}, "outSlope": {}}
        for t in (0, 2)]}}]
    mask = {"fileID": 31900000, "guid": "d0e49e94104d5b378425067b6d45a063"}
    write_unity(rig.assets / "Hinge.mask", (319, 31900000, "AvatarMask", {"m_Elements": [
        {"m_Path": path, "m_Weight": weight} for path, weight in
        (("Hinge", .5), ("Left", .5), ("Right", .25))]}))
    layers = [{"m_Name": name, "m_StateMachine": {"fileID": 101 if i == 0 else 201},
               "m_DefaultWeight": weight, "m_BlendingMode": int(i >= 3),
               "m_Mask": mask if i in (1, 3) else {"fileID": 0}}
              for i, (name, weight) in enumerate((
                  ("Base", 1), ("Needle", .4), ("Pulse", .3), ("Spring", .12), ("Resonance", .07)))]
    documents = [(91, 9100000, "AnimatorController", {"m_Name": "Indicator", "m_AnimatorLayers": layers,
                  "m_AnimatorParameters": [{"m_Name": "lift", "m_Type": 4, "m_DefaultBool": 0},
                                           {"m_Name": "LookScale", "m_Type": 1, "m_DefaultFloat": 0}]})]
    for base in (100, 200):
        documents.append((1107, base + 1, "AnimatorStateMachine", {
            "m_ChildStates": [{"m_State": {"fileID": base + i}} for i in (11, 12)],
            "m_DefaultState": {"fileID": base + 11}}))
        for i, (name, guid) in enumerate((("hold", "628b859900015667bcd700444d0a60f4"),
                                          ("lift", "2959e2a73c6151d9a3e06914b6a49475"))):
            documents.append((1102, base + 11 + i, "AnimatorState", {
                "m_Name": name, "m_Speed": 1, "m_Motion": {"fileID": 7400000, "guid": guid},
                "m_TimeParameter": parameter, "m_TimeParameterActive": int(base == 200 and i == 0),
                "m_Transitions": [{"fileID": base + 20 + i}]}))
            documents.append((1101, base + 20 + i, "AnimatorStateTransition", {
                "m_DstState": {"fileID": base + 12 - i}, "m_HasFixedDuration": 1,
                "m_TransitionDuration": .4, "m_Conditions": [
                    {"m_ConditionMode": 1 + i, "m_ConditionEvent": "lift"}]}))
    write_unity(rig.assets / "Indicator.controller", *documents)
    return rig


class LayeredPresentationTests(unittest.TestCase):
    def test_shared_time_parameter(self):
        with tempfile.TemporaryDirectory() as tmp:
            assets, _ = layered_rig(tmp).compile()
            for key in (71, 81):
                graph = read(assets / f"motion-{key}.json")
                self.assertNotIn("timeParameter", graph["states"][0])
                self.assertEqual(len(graph["graphLayers"]), 4)
                for layer in graph["graphLayers"]:
                    hold, lift = layer["graph"]["states"]
                    self.assertEqual(hold, {"name": "hold", "clip": 0, "loop": False,
                                            "duration": 2, "timeParameter": "LookScale"})
                    self.assertNotIn("timeParameter", lift)

    def test_invalid_time_binding(self):
        for parameter in ("lift", "unbound", ""):
            with self.subTest(parameter=parameter), tempfile.TemporaryDirectory() as tmp:
                with self.assertRaisesRegex(ValueError, "time-parameter"):
                    layered_rig(tmp, parameter).compile()


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--tester", type=Path, required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as root:
        output, _ = layered_rig(root).compile()
        subprocess.run([args.tester, "--layered-rig", output.parent / "project.azureproject"], check=True)
