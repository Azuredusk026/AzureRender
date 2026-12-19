import copy
import unittest

import numpy as np

from .atrium_gait_probe import check_route, delta_degrees, observe, signed_bend
from .atrium_motion_profile import configure, prepare


def transform(y, z=0):
    model = np.eye(4)
    model[:3, 3] = [0, y, z]
    return list(model.T.ravel())


def example():
    names = [f"{side}{joint}" for side in ("A", "B") for joint in range(3)]
    model = transform(0)
    joints = [dict(name=name, index=i, world=transform(1 - (i % 3) * .5, .1 if i % 3 == 1 else 0),
                   localRotation=[0, 0, 0, 1]) for i, name in enumerate(names)]
    pose = dict(model=model, joints=joints, animation=dict(clip=4, seconds=.25))
    trace = [dict(frame=n, nodes={"runner": copy.deepcopy(pose)}) for n in range(3)]
    foot = dict(planted=True, sole=[0]*3, animatedSole=[0, .01, 0])
    plant = dict(model=model, feet=[foot, foot], bones=[dict(index=1, rotation=[0, 0, 0, -1])])
    frame = dict(animations=[dict(node="runner", clip=4, time=.25, footPlant=plant)])
    runtime = dict(presentationErrors=[], scriptErrors=[], routeFrames=[copy.deepcopy(frame) for _ in trace])
    graph = dict(footPlant=dict(legs=[dict(joints=names[i:i+3], sole=[0]*3) for i in (0, 3)]))
    return runtime, trace, graph


class GaitProbeTests(unittest.TestCase):
    def test_profile_keeps_source_and_other_layers(self):
        graph = dict(schemaVersion=2, locomotion=dict(schemaVersion=1,
                     samples=[dict(clip=i, speed=s) for i, s in ((9, 0), (7, 1.2), (8, 3))]),
                     footPlant=dict(legs=[{}, {}], contacts=[dict(clip=i) for i in (7, 8, 9)]),
                     springBones=dict(chains=list(range(15))))
        before = copy.deepcopy(graph)
        candidate = configure(graph)
        self.assertEqual(graph, before)
        self.assertEqual(candidate["springBones"], graph["springBones"])
        self.assertEqual(candidate["locomotion"]["samples"][1]["strideLength"], 1.64)
        self.assertEqual(candidate["footPlant"]["contacts"][-1], graph["footPlant"]["contacts"][-1])
        graph["locomotion"]["samples"].reverse()
        with self.assertRaises(ValueError):
            configure(graph)

    def test_recipe_checks_input_before_writing(self):
        from pathlib import Path
        from tempfile import TemporaryDirectory
        with TemporaryDirectory() as tmp:
            source = Path(tmp) / "unknown.json"
            source.write_bytes(b"{}")
            out = Path(tmp) / "out.json"
            with self.assertRaises(ValueError):
                prepare(source, source, out)
            self.assertFalse(out.exists())

    def test_route_rejects_reversal_slip_and_missing_support(self):
        values = dict(frames=780, comparable=778, stancePairs=260, minimumFlexionDeg=5,
                      kneeDeltaMaxDeg=12, kneeDeltaP95Deg=7, slipMaxMm=.1,
                      correctionP95Mm=40, correctionMaxMm=100, soleDisagreementMaxMm=0,
                      rotationDisagreementMaxDeg=0)
        check_route(dict(left=values, right=values))
        for key, invalid in (("minimumFlexionDeg", -1), ("slipMaxMm", 1.1), ("stancePairs", 0),
                             ("comparable", 777), ("kneeDeltaMaxDeg", float("nan"))):
            with self.subTest(key=key), self.assertRaises(ValueError):
                check_route(dict(left=values, right={**values, key: invalid}))

    def test_hemisphere_and_pole(self):
        self.assertAlmostEqual(delta_degrees([0, 0, 0, 1], [0, 0, 0, -1]), 0)
        hip = np.array([0, 1, 0])
        for sign in (1, -1):
            angle = signed_bend(hip, np.array([0, .5, sign*.5]), np.zeros(3), np.array([0, 0, 1]))
            self.assertAlmostEqual(angle, sign*90)
        with self.assertRaises(ValueError):
            delta_degrees([0]*4, [0, 0, 0, 1])

    def test_frame_and_model_alignment(self):
        report, trace, graph = example()
        result = observe(report, trace, graph, "runner")
        self.assertEqual(result["left"]["stancePairs"], 2)
        self.assertAlmostEqual(result["right"]["correctionP95Mm"], 10)
        self.assertEqual(result["left"]["rotationDisagreementMaxDeg"], 0)
        with self.assertRaises(ValueError):
            observe(report, trace[:-1], graph, "runner")
        trace[1]["nodes"]["runner"]["model"] = transform(.5)
        with self.assertRaisesRegex(ValueError, "different frames"):
            observe(report, trace, graph, "runner")

    def test_reload_is_a_discontinuity(self):
        report, trace, graph = example()
        report["routeFrames"][2]["levelRevision"] = 2
        trace[2]["nodes"]["runner"]["joints"][1]["localRotation"] = [0, 0, 1, 0]
        result = observe(report, trace, graph, "runner")["left"]
        self.assertEqual(result["comparable"], 1)
        self.assertAlmostEqual(result["kneeDeltaMaxDeg"], 0)
        self.assertAlmostEqual(result["rotationDisagreementMaxDeg"], 180)


if __name__ == "__main__":
    unittest.main()
