"""Check skeletal eyelid input identity, timing and trace failures."""
import copy
import tempfile
import unittest
from pathlib import Path

import numpy as np

from .atrium_blink_profile import (
    HEAD, append, basis, controls, derive, gaze_motion, modify, paths, phase, sampled, verify_trace,
)


def fixture():
    def vector(x=0., y=0., z=0.):
        return dict(x=x, y=y, z=z)

    nodes = [dict(name=name, children=[i + 1]) for i, name in enumerate(HEAD)]
    nodes[-1]["children"] = []
    records = [dict(rid=i) for i in range(247)]
    names, base, ids, mapping = [], [], [], []
    for i in range(95):
        short = "Rt" if i < 20 else "Lf"
        name = f"eye{short}Joint" if i in (0, 20) else "test" + str(i)
        names.append(name)
        base.append(dict(boneID=i, boneNameHash=i+1, position=vector(.002), rotation=vector()))
        nodes[len(HEAD)-1]["children"].append(len(nodes))
        nodes.append(dict(name=name, translation=[-.002, 0., 0.]))
    for i, side in enumerate(("R", "L")):
        ids.append(f"eye_thinkcloseeyes_a_{side}_ctrl")
        mapping.append(dict(rid=i))
        rows = [dict(boneID=j, boneNameHash=j+1, position=vector(.001), rotation=vector(2),
                     scale=vector()) for j in range(20*i, 20*i+20)]
        records[i].update({"class": "SkeletalMorphMappingData", "data": dict(id=i, bones=rows)})
    source = dict(disableBlink=0, data=dict(allBoneNames=names, basePoseConfig=base,
                                          morphMappingNames=ids, morphMappingCfgs=mapping))
    return dict(nodes=nodes, scenes=[dict(nodes=[0])], buffers=[dict(byteLength=1)], bufferViews=[],
                accessors=[], animations=[{} for _ in range(12)]), source, records


def sample_trace():
    doc = dict(nodes=[dict(name="root", children=[1]), dict(name="lid")])
    items = {1: ("root/lid", np.array([0., .003, 0.]), np.array([0., 0., 0., 1.]))}
    clock = range(99, 119)
    rows = []
    for frame, t in enumerate(clock):
        world = np.eye(4).ravel().tolist()
        local = world.copy()
        local[13] = phase(t) * .003
        joints = [dict(index=0, name="root", world=world),
                  dict(index=1, name="lid", localRotation=[0., 0., 0., 1.], world=local)]
        anim = dict(clipLayers=[dict(id="focus"), dict(id="turn"),
                                dict(id="eyelids", weight=1, clip=12, seconds=phase(t))])
        rows.append(dict(frame=frame, nodes=dict(hero=dict(animation=anim, joints=joints))))
    return doc, items, rows, clock


class BlinkTests(unittest.TestCase):
    def test_registration_and_additive_samples(self):
        doc, source, reg = fixture()
        items, error = controls(doc, source, reg)
        self.assertEqual(error, [0., 0.])
        self.assertEqual(len(items), 38)
        self.assertNotIn(len(HEAD), items)
        self.assertNotIn(len(HEAD)+20, items)
        _, offset, rotation = next(iter(items.values()))
        np.testing.assert_allclose(offset, [-.001, 0., 0.])
        np.testing.assert_allclose(basis([90, 90, 0]) @ [0, 1, 0], [1, 0, 0], atol=1.e-14)
        np.testing.assert_allclose(sampled(rotation, np.array([0., 1.])), [[0, 0, 0, 1], rotation])
        original = copy.deepcopy(doc)
        result, data = append(doc, b"x", items)
        self.assertEqual(doc, original)
        self.assertEqual(len(result["animations"][-1]["channels"]), 76)
        self.assertEqual(data[:4], b"x\0\0\0")
        self.assertEqual(len(data), result["buffers"][0]["byteLength"])
        with self.assertRaises(ValueError):
            append(result, data, items)

    def test_reject_unmatched_controls(self):
        for key, change in [("scale", dict(x=1., y=0., z=0.)), ("boneNameHash", 1234),
                            ("position", dict(x=.5, y=0., z=0.)), ("rotation", dict(x=0., y=0., z=np.nan))]:
            doc, source, reg = fixture()
            reg[1]["data"]["bones"][2][key] = change
            with self.assertRaises(ValueError):
                controls(doc, source, reg)
        doc, source, reg = fixture()
        doc["nodes"][len(HEAD)+1]["translation"] = [.002, 0., 0.]
        with self.assertRaises(ValueError):
            controls(doc, source, reg)
        doc["nodes"][len(HEAD)-1]["children"].append(0)
        with self.assertRaises(ValueError):
            paths(doc)

    def test_phase_and_layer(self):
        self.assertEqual([i for i in range(774) if phase(i) == 1], [107, 108, 323, 324, 611, 612])
        self.assertEqual([phase(774+i) for i in range(15)], [0.] * 15)
        graph = dict(schemaVersion=5, clipLayers=[dict(id="focus", clip=10), dict(id="turn", clip=11)])
        lua = """ self.focusTime = 0
 self:set("azure.animator", "expression", string.format('{"clipLayerTimes":{"look":%.8f,"turn":%.8f}}', phase, turn))"""
        result, script = modify(graph, lua, sample_trace()[1])
        self.assertEqual(result["clipLayers"][-1]["bones"], ["root/lid"])
        self.assertEqual(len(graph["clipLayers"]), 2)
        self.assertIn('"blink":%.8f', script)
        with self.assertRaises(ValueError):
            modify(result, script, {})
        with self.assertRaises(ValueError):
            modify(graph, "", {})

    def test_trace_envelope_and_recovery(self):
        test = sample_trace()
        self.assertEqual(verify_trace(*test)["closed"], [8, 9])
        doc, items, rows, clock = test
        with self.assertRaises(ValueError):
            verify_trace(doc, items, rows[:10], clock[:10])
        repeat = copy.deepcopy(rows[8])
        repeat["frame"] = len(rows)
        result = verify_trace(doc, items, rows + [repeat], list(clock) + [107])
        self.assertEqual(result["closed"], [8, 9, 20])
        for key, delta in [("world", .001), ("localRotation", .01)]:
            doc, items, rows, clock = sample_trace()
            rows[9]["nodes"]["hero"]["joints"][1][key][0 if key == "localRotation" else 12] = delta
            with self.assertRaises(ValueError):
                verify_trace(doc, items, rows, clock)
        test[2][8]["nodes"]["hero"]["animation"]["clipLayers"][-1]["seconds"] = .8
        with self.assertRaises(ValueError):
            verify_trace(*test)

    def test_gaze_time_is_relative_to_first_key(self):
        doc, items, rows, _ = sample_trace()
        focus = rows[0]["nodes"]["hero"]["animation"]["clipLayers"][0]
        focus.update(clip=10, seconds=.125, weight=.45)
        clip = dict(channels=[dict(sampler=0, target=dict(node=1, path="translation"))],
                    samplers=[dict(input=0, output=1)])
        doc.update(animations=[{}] * 10 + [clip],
                   accessors=[dict(type=k, count=2, bufferView=i, componentType=5126)
                              for i, k in enumerate(["SCALAR", "VEC3"])],
                   bufferViews=[dict(buffer=0, byteOffset=offset) for offset in [0, 8]])
        data = np.array([.25, .75, 2., 1., 0., 6., 1., 0.], dtype="<f4").tobytes()
        np.testing.assert_allclose(gaze_motion(doc, data, items, rows[:1])[1], [[.45, 0., 0.]])
        with self.assertRaises(ValueError):
            gaze_motion(doc, None, items, rows[:1])
        clip["channels"][0]["target"]["path"] = "rotation"
        with self.assertRaises(ValueError):
            gaze_motion(doc, data, items, rows[:1])

    def test_fail_before_loading_substitute_avatar(self):
        with tempfile.TemporaryDirectory() as path:
            model = Path(path) / "model.glb"
            model.write_bytes(b"unknown")
            with self.assertRaises(ValueError):
                derive(model, {}, "", Path(path))


if __name__ == "__main__":
    unittest.main()
