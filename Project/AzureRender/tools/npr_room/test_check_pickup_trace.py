"""Synthetic draw traces for pickup and return checks."""

import unittest

from tools.npr_room.check_pickup_trace import check


def sample(frame, placed):
    nodes = {"actor": {"animation": {"clip": 3, "seconds": frame / 60}}, "surface": {}}
    nodes.update({"object": {}, "shadow": {}} if placed else {"hand": {}})
    return {"frame": frame, "nodes": nodes}


class PickupTraceTests(unittest.TestCase):
    def setUp(self):
        self.rows = [sample(i, placed) for i, placed in enumerate([True, False, False, True])]
        self.roles = dict(actor="actor", clip=3, placed="object", held="hand",
                          shadow="shadow", required=["surface"])

    def test_transition_frames(self):
        result = check([{"frame": -1, "nodes": {}}, *self.rows], **self.roles)
        self.assertEqual((result["frames"], result["heldFrames"]), (4, 2))
        self.assertEqual([t["frame"] for t in result["transitions"]], [1, 3])

    def test_stale_or_missing_shadow_and_duplicate_object(self):
        for i, role in [(1, "shadow"), (3, "shadow"), (2, "object"), (1, "hand"), (2, "surface")]:
            nodes = self.rows[i]["nodes"]
            saved = nodes.copy()
            if role in nodes:
                del nodes[role]
            else:
                nodes[role] = {}
            with self.subTest(frame=i, role=role), self.assertRaisesRegex(ValueError, f"frame {i}"):
                check(self.rows, **self.roles)
            self.rows[i]["nodes"] = saved

    def test_incomplete_or_repeated_action(self):
        for rows in [[], self.rows[1:], self.rows[:-1], self.rows[:1] + self.rows[2:],
                     self.rows + [sample(4, False), sample(5, True)]]:
            with self.subTest(length=len(rows)), self.assertRaises(ValueError):
                check(rows, **self.roles)

    def test_reversed_time_and_ambiguous_roles(self):
        self.rows[2]["nodes"]["actor"]["animation"]["seconds"] = 0
        with self.assertRaisesRegex(ValueError, "Discontinuous"):
            check(self.rows, **self.roles)
        with self.assertRaisesRegex(ValueError, "distinct"):
            check(self.rows, **dict(self.roles, shadow="object"))
