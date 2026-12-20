"""Geometry and failure cases for the local indirect-lighting audit."""
import copy
import unittest

import numpy as np

from .atrium_bounce_audit import check_pair, measure, project, values
from .indirect_light_fixture import component, node


def fixture():
    hero = node("hero", [0, 0, 0], resource="body")
    scene = {"nodes": [hero]}
    lit = copy.deepcopy(scene)
    blocker = component("azure.indirect-light-blocker", dict(enabled=True, opacity=1.))
    lit["nodes"][0]["components"][blocker["type"]] = blocker
    for key in ("azure.indirect-light-grid", "azure.diffuse-reflector"):
        lit["nodes"].append(node(key, [0, 0, 0], components=[component(key, {"enabled": True})]))
    return lit, scene


class BounceTest(unittest.TestCase):
    def test_only_lighting(self):
        lit, scene = fixture()
        before = copy.deepcopy(lit)
        self.assertEqual(check_pair(lit, scene)[1]["receivers"], 1)
        self.assertEqual(before, lit)
        lit["nodes"][0]["resourceId"] = "other"
        with self.assertRaisesRegex(ValueError, "Non-lighting"):
            check_pair(lit, scene)

    def test_receiver_visibility(self):
        lit, scene = fixture()
        lit["nodes"][-1]["components"]["azure.renderable"]["data"]["visible"] = True
        with self.assertRaisesRegex(ValueError, "Visible"):
            check_pair(lit, scene)

    def test_blocker(self):
        lit, scene = fixture()
        lit["nodes"][0]["components"]["azure.indirect-light-blocker"]["data"]["enabled"] = False
        with self.assertRaisesRegex(ValueError, "Invalid blocker"):
            check_pair(lit, scene)

    def test_project(self):
        view = dict(width=200, height=100, cameraUp=[0, 1, 0], qaCameraPosition=[0, 0, 1],
                    qaCameraTarget=[0, 0, 0], cameraLens=dict(projection="perspective", nearPlane=.05,
                    offsetNdc=[0, 0], verticalFovRadians=np.pi/2))
        projected = project(np.array([[0, 0, 0], [1, 1, 0]]), view)
        np.testing.assert_allclose(projected, [[100, 50], [150, 0]], atol=1.e-6)
        with self.assertRaisesRegex(ValueError, "near plane"):
            project(np.array([[0., 0., 1.]]), view)

    def test_accessor(self):
        spec = dict(bufferView=0, componentType=5123, type="VEC4", count=1, byteOffset=2)
        doc = dict(bufferViews=[dict(buffer=0, byteLength=10)], accessors=[spec])
        raw = np.arange(5, dtype="<u2").tobytes()
        np.testing.assert_array_equal(values(doc, raw, 0), [[1, 2, 3, 4]])
        spec["count"] += 1
        with self.assertRaisesRegex(ValueError, "range"):
            values(doc, raw, 0)

    def test_margin(self):
        ref = np.zeros((40, 40, 3), np.uint8)
        shot = ref.copy()
        mask = np.zeros((40, 40), np.uint8)
        mask[10:30, 10:30] = 1
        shot[8:32, 8:32] = 1
        shot[15, 15, 1] = 255
        result = measure(shot, ref, mask)
        self.assertEqual(result["samples"]["inside"]["pixels"], 12*12)
        self.assertEqual(result["samples"]["inside"]["above3"], 1)
        self.assertEqual(result["samples"]["outside"]["changed"], 0)
        self.assertEqual(result["clipGrowth"], 1)
        with self.assertRaisesRegex(ValueError, "Empty"):
            measure(shot, ref, mask*0)


if __name__ == "__main__":
    unittest.main()
