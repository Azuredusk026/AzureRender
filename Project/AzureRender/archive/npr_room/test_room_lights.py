"""Verify the original room light transform and the active desktop layer."""

import math
import unittest

from tools.npr_room.room_desktop_lamp import aim_at_support, support_point
from tools.npr_room.room_lights import light_inventory, cloud_lights


class RoomLightTests(unittest.TestCase):
    def test_transform_lighting_axis_and_filter_by_active_hierarchy(self):
        def transform(game, parent, position, rotation, scale):
            return {"m_GameObject": {"fileID": game}, "m_Father": {"fileID": parent},
                    "m_LocalPosition": dict(zip("xyz", position)), "m_LocalRotation": dict(zip("xyzw", rotation)),
                    "m_LocalScale": dict(zip("xyz", scale))}

        def game(name, transform_id, active=1):
            return {"m_Name": name, "m_IsActive": active,
                    "m_Component": [{"component": {"fileID": transform_id}}]}

        def light(game_id, mask):
            return {"m_GameObject": {"fileID": game_id}, "m_Enabled": 1, "m_Type": 0, "m_Intensity": .8,
                    "m_Color": {"r": .8, "g": .9, "b": 1, "a": 1}, "m_Range": 4, "m_CullingMask": {"m_Bits": mask},
                    "m_SpotAngle": 60, "m_InnerSpotAngle": 30}

        class Scene:
            s = math.sqrt(.5)
            data = {
                1: game("Cloudy", 3), 2: game("Spot", 4),
                3: transform(1, 0, (0, 0, 2), (0, 0, 0, 1), (2, 3, 4)),
                4: transform(2, 3, (1, 0, 0), (0, s, 0, s), (1, 1, 1)),
                5: light(2, 4294967295), 6: light(2, 0),
            }
            documents = {key: (kind,) for key, kind in zip(data, (1, 1, 4, 4, 108, 108))}
            def read(self, key):
                return self.data[key]

        lights = light_inventory(Scene())
        self.assertEqual(len(lights), 2)
        rows = cloud_lights(lights)
        self.assertEqual([row["fileID"] for row in rows], [5])
        self.assertEqual(rows[0]["position"], [2, 0, -2])
        for a, b in zip(rows[0]["direction"], (1, 0, 0)):
            self.assertAlmostEqual(a, b)
        self.assertAlmostEqual(rows[0]["shape"]["innerCone"], math.pi / 12)
        self.assertAlmostEqual(rows[0]["shape"]["outerCone"], math.pi / 6)


    def test_desktop_spot_follows_registered_pixel_in_engine_coordinates(self):
        def entries(matrix):
            return {f"m{row}{col}": value for row, values in enumerate(matrix)
                    for col, value in enumerate(values)}

        frame = {
            "width": 100, "height": 100,
            "worldToCamera": entries(((1, 0, 0, 0), (0, 1, 0, -1), (0, 0, 1, 0), (0, 0, 0, 1))),
            "projection": entries(((1, 0, 0, 0), (0, 1, 0, 0), (0, 0, -1.02, -.2), (0, 0, -1, 0))),
        }
        target = support_point(frame, (50, 75), 0.0)
        for actual, expected in zip(target, (0., 0., 2.), strict=True):
            self.assertAlmostEqual(actual, expected, places=13)
        with self.assertRaisesRegex(ValueError, "does not intersect"):
            support_point(frame, (50, 50), 0.0)

        light = {"id": "desk", "nodeId": "desk", "radius": 3,
                 "shape": {"type": "spot", "direction": [0, -1, 0]}}
        transform = {"azure.transform": {"data": {"translation": [0, 1, 1]}}}
        level = {"lights": [light], "nodes": [{"id": "desk", "components": transform}]}
        proof = aim_at_support(level, "desk", target)
        self.assertAlmostEqual(proof["previousAngularErrorDegrees"], 45.0)
        self.assertAlmostEqual(light["shape"]["direction"][2], math.sqrt(.5))


if __name__ == "__main__":
    unittest.main()
