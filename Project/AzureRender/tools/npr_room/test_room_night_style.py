"""Independent angular response and point-light fixtures."""

from copy import deepcopy
from io import BytesIO
from pathlib import Path
import tempfile
import unittest

import numpy as np
from PIL import Image

from tools.npr_room.room_night_style import (
    BOUNCE, PAPER_LIGHT, digest, lamp_fill, linear_color, soft_band, verify_inputs,
)


class NightStyleTests(unittest.TestCase):
    def test_linear_light_keeps_endpoints_and_decodes_midtone(self):
        np.testing.assert_allclose(linear_color([0, .5, 1]), [0, .21404114, 1])
        self.assertAlmostEqual(linear_color([.025]*3)[0], .025/12.92)
        for rgb in ([1, 2], [True, 0, 0], [np.nan]*3, [-.1]*3, [1.1]*3):
            with self.assertRaises(ValueError):
                linear_color(rgb)

    def test_response_keeps_both_plateaus_and_a_finite_transition(self):
        for border, lo, hi in ((.56, [1, 2, 4], [210]*3), (.6, [6]*3, [225]*3)):
            with Image.open(BytesIO(soft_band(border, .024, lo, hi))) as image:
                row = np.asarray(image)[0].astype(int)
            np.testing.assert_array_equal(row[0], [*lo, 255])
            np.testing.assert_array_equal(row[-1], [*hi, 255])
            self.assertTrue((np.diff(row, axis=0) >= 0).all())
            inside = (row[:, 0] > lo[0]) & (row[:, 0] < hi[0])
            self.assertTrue(4 <= inside.sum() <= 7)
            self.assertTrue((abs(np.flatnonzero(inside)/255-border) <= .012).all())
        for border, width in ((.4, 0), (.99, .1), (float("nan"), .1)):
            with self.assertRaises(ValueError):
                soft_band(border, width, [0]*3, [255]*3)

    def test_fill_tracks_the_fixture_without_moving_the_key_or_other_phases(self):
        def node(key, position):
            return dict(id=key, components={"azure.transform": dict(data=dict(translation=position))})

        scene = dict(lights=[
            dict(id=PAPER_LIGHT, nodeId="anchor", enabled=False, shape=dict(type="spot")),
            dict(id=BOUNCE, nodeId="fill", enabled=False, shape=dict(type="point")),
            dict(id="day", nodeId="sun", enabled=True, shape=dict(type="directional"))],
            nodes=[node("anchor", [7, 2, -3]), node("fill", [1, 0, 0])])
        before = deepcopy(scene)
        lamp_fill(scene)
        for index in (0, 2):
            self.assertEqual(scene["lights"][index], before["lights"][index])
        self.assertEqual(scene["nodes"][1], node("fill", [7, 2, -3]))
        self.assertFalse(scene["lights"][1]["enabled"])
        self.assertEqual(scene["lights"][1]["shape"]["falloff"], "inverse-square")
        again = deepcopy(scene)
        lamp_fill(scene)
        self.assertEqual(scene, again)
        scene["lights"][1]["nodeId"] = "anchor"
        with self.assertRaises(ValueError):
            lamp_fill(scene)

    def test_staging_rejects_unknown_inputs_and_external_paths(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            states = {"before": None, "after": digest(b"expected")}
            verify_inputs(root, {"record": states})
            (root/"record").write_bytes(b"expected")
            verify_inputs(root, {"record": states})
            (root/"record").write_bytes(b"changed")
            for path in ("record", "../other"):
                with self.assertRaises(ValueError):
                    verify_inputs(root, {path: states})
