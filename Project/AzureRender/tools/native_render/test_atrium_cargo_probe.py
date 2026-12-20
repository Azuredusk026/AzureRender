import copy
import unittest

import numpy as np

from .atrium_cargo_probe import agrees, corrected_slots, mip_levels, mip_sample, phase_sample, visible_nodes


def fixture():
    doc = dict(nodes=[], accessors=[], bufferViews=[], buffers=[dict(byteLength=0)], meshes=[],
               scenes=[dict(nodes=[0, 1])])
    data = bytearray()

    def put(values):
        values = np.asarray(values, "<f4")
        kind = "SCALAR" if values.ndim == 1 else "VEC3"
        key = len(doc["accessors"])
        doc["accessors"].append(dict(type=kind, count=len(values), componentType=5126, bufferView=key))
        doc["bufferViews"].append(dict(buffer=0, byteOffset=len(data), byteLength=values.nbytes))
        data.extend(values.tobytes())
        return key

    time = put([0, 1, 2])
    visible = put([1, 1, 1])
    opacity = []
    anim = dict(channels=[], samplers=[], extensions={"AZURE_node_opacity": dict(channels=opacity)})
    doc["animations"] = [anim]
    proof = dict(phase=.5, matches=[])
    for i in range(2):
        bounds = [[0, 3*i, 0], [1+.08*i, 3*i+1, 1]]
        doc["meshes"].append(dict(primitives=[dict(attributes=dict(POSITION=put(bounds)))]))
        doc["nodes"].append(dict(mesh=1-i, translation=[0, 6*i-3, 0]))
        positions = put([[0, 6*i-3+v, 0] for v in (-1, 1, 3)])
        anim["channels"].append(dict(sampler=len(anim["samplers"]), target=dict(node=i, path="translation")))
        anim["samplers"].append(dict(input=time, output=positions))
        opacity.append(dict(node=i, sampler=len(anim["samplers"])))
        anim["samplers"].append(dict(input=time, output=visible, interpolation="STEP"))
        proof["matches"].append(dict(event=[25, i], node=i, observedMesh=i, bounds=bounds))
    doc["buffers"][0]["byteLength"] = len(data)
    return doc, bytes(data), proof


class CargoProbeTests(unittest.TestCase):
    def test_phase_samples_and_discontinuities(self):
        values = [[0], [1], [0]]
        self.assertEqual(phase_sample([0, 1, 2], values, .5, "LINEAR")[0], .5)
        self.assertEqual(phase_sample([0, 1, 2], values, .99, "STEP")[0], 0.)
        self.assertEqual(phase_sample([0, 1, 2], values, 1., "STEP")[0], 1.)
        for times, phase, kind in [([0, 1, 1], 1., "STEP"), ([0, 1, 2], -.01, "LINEAR"),
                                   ([0, 1, 2], .5, "CUBICSPLINE")]:
            with self.assertRaises(ValueError):
                phase_sample(times, values, phase, kind)

    def test_rebase_preserves_motion_and_original_binary(self):
        doc, binary, track = fixture()
        saved = copy.deepcopy(doc)
        updated, output, changes = corrected_slots(doc, binary, track)
        self.assertEqual(saved, doc)
        self.assertEqual(output[:len(binary)], binary)
        self.assertEqual(len(changes), 2)
        self.assertEqual([entry["mesh"] for entry in updated["nodes"]], [0, 1])
        for phase in (0., .25, .5, .75, 1., 2.):
            for _, transform, _ in visible_nodes(updated, output, phase):
                np.testing.assert_allclose(transform[:3, 3], [0, 2*phase-1, 0], atol=1.e-6)

    def test_rejects_another_slot_along_the_trajectory(self):
        doc, binary, track = fixture()
        track["phase"] = .75
        with self.assertRaisesRegex(ValueError, "different trajectory"):
            corrected_slots(doc, binary, track)

    def test_no_motion_change_for_equal_size(self):
        doc, binary, track = fixture()
        for item in track["matches"]:
            item["bounds"][1][0] = 1.
        index = doc["meshes"][1]["primitives"][0]["attributes"]["POSITION"]
        offset = doc["bufferViews"][index]["byteOffset"] + 12
        mutable = bytearray(binary)
        mutable[offset:offset+4] = np.float32(1.).tobytes()
        new, data, changes = corrected_slots(doc, bytes(mutable), track)
        self.assertEqual((new, data, changes), (doc, bytes(mutable), []))

    def test_observations_must_have_unique_slots_and_true_bounds(self):
        doc, binary, track = fixture()
        for key, invalid in (("observedMesh", 1), ("node", 1), ("bounds", [[0, 0, 0], [8, 8, 8]])):
            other = copy.deepcopy(track)
            other["matches"][0][key] = invalid
            with self.assertRaises(ValueError):
                corrected_slots(doc, binary, other)
        doc["animations"][0]["channels"][1]["sampler"] = 0
        with self.assertRaises(ValueError):
            corrected_slots(doc, binary, track)

    def test_footprint_rejects_edges_gaps_and_seams(self):
        y, x = np.indices((3, 3)).reshape(2, -1)
        coords = np.c_[x, y] / 16.
        coords[4] += 2.
        mip, valid = mip_levels(x, y, coords, (3, 3), np.array([64, 64]))
        np.testing.assert_array_equal(np.flatnonzero(valid), [0])
        self.assertEqual(mip[0], 2)
        red = np.zeros((64, 64, 3), dtype=np.float32)
        red[::2, :, 0] = 1.
        np.testing.assert_allclose(mip_sample(red, coords[valid], mip), [[.5, 0, 0]])
        with self.assertRaises(ValueError):
            mip_levels(x[[0, 0]], y[[0, 0]], coords[:2], (3, 3), [64, 64])

    def test_per_track_holdout_is_required(self):
        split = dict(samples=1024, greenCorrelation=-.88, errors={"xy": dict(mean=4.), "xY": dict(mean=1.)})
        row = dict(albedoMae=3., roughnessMae=3., folds=dict(discovery=split, validation=split))
        proof = dict(supported=True)
        rows = [copy.deepcopy(row) for _ in range(10)]
        self.assertTrue(agrees(proof, rows))
        rows[-1]["folds"]["validation"] = dict(split, samples=300)
        self.assertFalse(agrees(proof, rows))
        self.assertFalse(agrees(proof, rows[:-1]))


if __name__ == "__main__":
    unittest.main()
