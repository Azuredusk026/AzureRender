import copy
import tempfile
import unittest
from pathlib import Path

import numpy as np

from .atrium_expression_profile import (JOINTS, SOURCE_CLIP, append_filtered_layer, bind, inject,
                                         inspect_tracks, layer, ordered_paths, prepare, smooth_curve)


def rig():
    count = max(JOINTS) + 1
    nodes = [dict(name=JOINTS.get(i, str(i))) for i in range(count)]
    nodes[0] = dict(name="Face_Head", children=list(JOINTS))
    nodes[1] = dict(name="Root", children=[0])
    return dict(nodes=nodes, skins=[dict(joints=list(range(count)))])


def image():
    doc = rig()
    clip = dict(name=SOURCE_CLIP, samplers=[], channels=[])
    doc.update(animations=[{}, clip], bufferViews=[], accessors=[])
    binary = bytearray()

    def pack(value, kind):
        idx = len(doc["accessors"])
        raw = np.asarray(value, dtype="<f4").tobytes()
        doc["bufferViews"].append(dict(buffer=0, byteOffset=len(binary), byteLength=len(raw)))
        doc["accessors"].append(dict(type=kind, componentType=5126, count=len(value), bufferView=idx))
        binary.extend(raw)
        return idx

    times = pack(np.arange(1, 66) / 60., "SCALAR")
    phase = np.linspace(0, .04, 65)
    for joint in JOINTS:
        eye = joint in (48, 67)
        value = np.zeros((65, 4 if eye else 3))
        if eye:
            value[:, 1] = np.sin(phase)
            value[:, 3] = np.cos(phase)
        else:
            value[:, 0] = phase * .02
        target = dict(node=joint, path="rotation" if eye else "translation")
        clip["channels"].append(dict(target=target, sampler=len(clip["samplers"])))
        clip["samplers"].append(dict(input=times, output=pack(value, "VEC4" if eye else "VEC3")))
    return doc, binary


class ExpressionTests(unittest.TestCase):
    def test_exact_face_mask_keeps_body_motion(self):
        graph = dict(schemaVersion=2, locomotion=dict(samples=[9, 7, 8]), footPlant=dict(enabled=True))
        saved = copy.deepcopy(graph)
        paths = ordered_paths(rig())
        result = layer(graph, paths)
        self.assertEqual(graph, saved)
        self.assertEqual(result["locomotion"], saved["locomotion"])
        self.assertEqual(result["footPlant"], saved["footPlant"])
        track, = result["clipLayers"]
        self.assertEqual(len(track["bones"]), 12)
        self.assertEqual((track["clip"], track["blendMode"], track["loop"]), (1, "additive", False))
        with self.assertRaises(ValueError):
            layer(result, paths)
        with self.assertRaises(ValueError):
            layer(graph, paths[:-1] + ["Root/Face_Head/jawJoint"])

    def test_antipodal_samples_and_finite_support(self):
        samples = np.tile([0., 0., 0., 1.], (65, 1))
        samples[::2] *= -1
        filtered = smooth_curve(samples, True)
        np.testing.assert_allclose(filtered, np.tile(samples[0], (65, 1)))
        pulse = np.zeros((65, 3))
        pulse[24, 1] = 1.
        result = smooth_curve(pulse, False)
        self.assertEqual(np.argmax(result[:, 1]), 24)
        self.assertTrue(np.all(result[:18] == 0.) and np.all(result[31:] == 0.))
        self.assertAlmostEqual(np.sum(result[:, 1]), 1., places=6)
        samples[10] = [1., 0., 0., 0.]
        with self.assertRaises(ValueError):
            smooth_curve(samples, True)

    def test_private_facial_clip_keeps_all_source_keys(self):
        doc, binary = image()
        doc["buffers"] = [{"byteLength": len(binary)}]
        copy_doc, data = append_filtered_layer(doc, binary)
        self.assertEqual(copy_doc["animations"][:-1], doc["animations"])
        self.assertEqual(data[:len(binary)], binary)
        self.assertEqual(copy_doc["nodes"], doc["nodes"])
        self.assertEqual(len(copy_doc["animations"][-1]["channels"]), len(JOINTS))

    def test_track_identity_and_bounds(self):
        doc, binary = image()
        measured = inspect_tracks(doc, binary)
        self.assertAlmostEqual(measured[65]["maximum"], .8, places=5)
        self.assertAlmostEqual(measured[48]["maximum"], np.degrees(.08), places=4)
        for change in ("missing", "step", "unbounded"):
            check = copy.deepcopy(doc)
            buffer = bytearray(binary)
            clip = check["animations"][1]
            if change == "missing":
                clip["channels"].pop()
            elif change == "step":
                clip["samplers"][0]["interpolation"] = "STEP"
            else:
                np.frombuffer(buffer, dtype="<f4")[-1] = .003
            with self.assertRaises(ValueError):
                inspect_tracks(check, buffer)

    def test_ambiguous_and_cyclic_paths_fail(self):
        for parent in (1, 48):
            doc = rig()
            doc["nodes"][parent].setdefault("children", []).append(48 if parent == 1 else 1)
            with self.assertRaises(ValueError):
                ordered_paths(doc)

    def test_script_keeps_existing_restart(self):
        source = "function update(dt)\n if self:pressed('restart') then reset() end\nend\n"
        result = inject(source)
        self.assertIn("clipLayerTimes", result)
        self.assertTrue(result.endswith(source.split("\n", 1)[1]))
        with self.assertRaises(ValueError):
            inject(result)
        actor = dict(id="hero", components={
            "azure.script": {"data": {"asset": "assets:/atrium-safety.lua"}},
            "azure.animator": {"data": {"asset": "assets:/joint-playable-speed-blend.json"}}})
        scene = dict(nodes=[actor])
        changed = bind(scene)
        self.assertEqual(actor["components"]["azure.script"]["data"]["asset"], "assets:/atrium-safety.lua")
        with self.assertRaises(ValueError):
            bind(changed)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            with self.assertRaises(FileNotFoundError):
                prepare(root, root / "unknown", root / "new")
            self.assertFalse((root / "new").exists())


if __name__ == "__main__":
    unittest.main()
