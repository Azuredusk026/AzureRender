import unittest
from copy import deepcopy

from tools.npr_room.local_shadows.desk_fill import candidate


class DeskFillTest(unittest.TestCase):
    def setUp(self):
        self.bindings = dict(lamp="a", bounce="b")
        self.key = "azure.object-shadow"
        shadow = dict(version=1, data=dict(enabled=True, atlasPage=8))
        self.level = dict(
            nodes=[dict(id="a", components={self.key: shadow}), dict(id="b", components={})],
            lights=[dict(id="b", nodeId="b", shape=dict(type="point", falloff="inverse-square"),
                         radius=1, intensity=0.24, enabled=False)],
        )

    def test_only_shadow_changes_in_control(self):
        original = deepcopy(self.level)
        active = candidate(self.level, self.bindings, True)
        control = candidate(self.level, self.bindings, False)
        self.assertEqual(original, self.level)
        self.assertEqual(active["nodes"][0], original["nodes"][0])
        light, = active["lights"]
        self.assertEqual(light["intensity"], 0.24)
        self.assertFalse(light["enabled"])
        self.assertEqual(light["shape"]["falloff"], "inverse-square")
        shadow = active["nodes"][1]["components"][self.key]["data"]
        self.assertTrue(shadow["enabled"])
        shadow["enabled"] = False
        self.assertEqual(active, control)

    def test_protect_existing_shadow_and_atlas(self):
        active = candidate(self.level, self.bindings, True)
        with self.assertRaises(ValueError):
            candidate(active, self.bindings, True)
        self.level["nodes"][0]["components"][self.key]["data"]["atlasPage"] = 0
        with self.assertRaises(ValueError):
            candidate(self.level, self.bindings, True)
