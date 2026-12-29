"""The same human semantics may use different hierarchies and local axes."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import copy
import unittest

import numpy as np

from humanoid_contract import bind_humanoid, parents_from_children
from retarget_animation import retarget_samples


def skeleton(prefix, size):
    nodes, paths = [], {}

    def add(key, parent, offset):
        # Left and right sides intentionally share terminal names.
        name = prefix + ("ankle" if key.endswith("Foot") else key)
        index = len(nodes)
        nodes.append(dict(name=name, translation=[v * size for v in offset], children=[]))
        if parent is not None:
            nodes[parent]["children"].append(index)
        paths[key] = (paths[list(paths)[parent]] + "/" if parent is not None else "") + name
        return index

    hips = add("hips", None, [0, 1, 0])
    spine = add("spine", hips, [0, .3, 0])
    add("head", spine, [0, .4, 0])
    for side, sign in (("left", 1), ("right", -1)):
        arm = add(side+"UpperArm", spine, [.2*sign, .2, 0])
        elbow = add(side+"LowerArm", arm, [.3*sign, 0, 0])
        add(side+"Hand", elbow, [.25*sign, 0, 0])
        thigh = add(side+"UpperLeg", hips, [.1*sign, 0, 0])
        knee = add(side+"LowerLeg", thigh, [0, -.5, 0])
        add(side+"Foot", knee, [0, -.5, 0])
    return nodes, dict(schemaVersion=1, bones=paths)


class ContractTests(unittest.TestCase):
    def test_distinct_avatars(self):
        source, a = skeleton("s:", 1)
        target, b = skeleton("t_", 2)
        target[1]["rotation"] = [0, 0, 2**-.5, 2**-.5]
        rest = [[n["translation"], [0, 0, 0, 1], [1, 1, 1]] for n in source]
        moved = copy.deepcopy(rest)
        moved[0][0] = [2, 1.1, 8]
        sample = dict(nodes=[dict(name=n["name"], parent=p, rest=t)
                             for n, p, t in zip(source, parents_from_children(source), rest)],
                      clips=[dict(frames=[dict(time=0, transforms=rest), dict(time=1, transforms=moved)])])
        frames, measured = retarget_samples(dict(nodes=target), sample, {}, None, loop=False, rigs=(a, b))
        self.assertEqual(measured["mappedJoints"], 15)
        self.assertAlmostEqual(measured["translationScale"], 2.)
        np.testing.assert_allclose(frames[1][0][0], [0, 2.2, 0])
        np.testing.assert_allclose(frames[1][1][1], target[1]["rotation"], atol=1.e-7)
        target[7]["translation"] = [0, 0, 0]
        with self.assertRaisesRegex(ValueError, "Degenerate"):
            retarget_samples(dict(nodes=target), sample, {}, None, rigs=(a, b))

    def test_missing_ambiguous_and_inverted_chain(self):
        nodes, contract = skeleton("", 1)
        parents = parents_from_children(nodes)
        for case in ("missing", "ambiguous", "inverted", "cycle", "duplicate"):
            with self.subTest(case=case), self.assertRaises(ValueError):
                ns, ps, spec = copy.deepcopy((nodes, parents, contract))
                bones = spec["bones"]
                if case == "missing":
                    del bones["rightHand"]
                elif case == "ambiguous":
                    ns.append(ns[2])
                    ps.append(ps[2])
                elif case == "inverted":
                    bones["leftLowerLeg"], bones["leftFoot"] = bones["leftFoot"], bones["leftLowerLeg"]
                elif case == "cycle":
                    ps[0] = 1
                else:
                    bones["head"] = bones["spine"]
                bind_humanoid(ns, ps, spec)


if __name__ == "__main__":
    unittest.main()
