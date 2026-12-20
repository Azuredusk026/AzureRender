import json
import tempfile
import unittest
from pathlib import Path

import numpy as np

from .indirect_light_fixture import create, level
from .indirect_light_probe import check_bounce, check_coverage, check_mirror, check_selection, difference
from .transport_capture import SUITES, capture, command


class TransportProbeTests(unittest.TestCase):
    def test_reflected_opacity(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "case"
            create(root)
            for name, value in (("mirror-hidden", 0.), ("mirror-fading", .5)):
                record, = [x for x in level(name)["resources"] if x["id"] == "red"]
                path = root / "assets" / record["asset"].split(":/")[1]
                node, = json.loads(path.read_bytes())["nodes"]
                self.assertEqual(node["extensions"]["AZURE_node_opacity"]["opacity"], value)
        values = {"mirror": 6, "mirror-hidden": 0, "mirror-fading": 4, "mirror-weighted": 4}
        still = {k: dict(absolute=v) for k, v in values.items()}
        check_coverage(still)
        for key in still:
            with self.assertRaises(ValueError):
                check_coverage({**still, key: dict(absolute=2)})

    def test_capture_contract_and_fresh_prefix(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            (root / "shaders").mkdir()
            player = root / "player"
            player.touch()
            for suite, modes in SUITES.items():
                for mode in modes:
                    args = command(player, root, root, root, mode)
                    self.assertEqual("--qa-isolation" in args, suite == "bounce")
                    self.assertEqual(args[args.index("--capture-frames") + 1], "54" if mode.endswith("moving") else "1")
            prefix = root / "case"
            with self.assertRaises(ValueError):
                capture(player, root, prefix, "mirror", 0.)
            (root / "case-mirror-off").mkdir()
            with self.assertRaises(FileExistsError):
                capture(player, root, prefix, "mirror", 1.)
            self.assertFalse(prefix.exists())

    def test_fixture_is_independent(self):
        with tempfile.TemporaryDirectory() as directory:
            folder = Path(directory)
            create(folder)
            self.assertTrue((folder / "assets/move.lua").exists())
            self.assertIn("assets:/scene.azurelevel", (folder / "test.azureproject").read_text())
            for mode in ("moving", "mirror-moving"):
                for item in level(mode)["resources"]:
                    asset = folder / item["asset"].replace(":/", "/")
                    self.assertEqual(len(json.loads(asset.read_bytes())["materials"]), 1)
            with self.assertRaises(FileExistsError):
                create(folder)

    def test_rgb_signed_subtraction_and_centroid(self):
        control = np.zeros((4, 6, 3), np.uint8)
        control[3, 4] = [0, 0, 255]
        image = np.zeros_like(control)
        image[3, 2] = [255, 0, 0]
        result = difference(image, control)
        self.assertEqual(result["absolute"], 510)
        self.assertEqual(result["center"], [3., 3.])
        self.assertEqual(result["pixels"], 2)
        self.assertAlmostEqual(result["deltaRgb"][2], -255. / 24)
        self.assertEqual(difference(image, image)["center"], [None, None])
        with self.assertRaises(ValueError):
            difference(image[1:], control)

    def test_bounce_transition_controls(self):
        lit = dict(absolute=100, deltaRgb=[1., .1, .05], pixels=10)
        dark = dict(absolute=0)
        motion = [lit] * 13 + [dict(absolute=5)] * 12 + [lit] * 13 + [dark] * 16
        still = dict(on=lit, dark=dark, blocked=dark)
        check_bounce(still, motion)
        with self.assertRaises(ValueError):
            check_bounce(dict(still, blocked=lit), motion)
        with self.assertRaises(ValueError):
            check_bounce(still, [lit] * 54)
        with self.assertRaises(ValueError):
            check_bounce(still, motion[:38] + [lit] * 16)
        with self.assertRaises(ValueError):
            check_bounce(still, motion[:16] + [lit] + motion[17:])

    def test_mirror_clipping_filter_and_travel(self):
        center = dict(absolute=14, deltaRgb=[1, 0, 0], center=[5, 3], pixels=2, edge=16)
        left, right = (dict(center, center=[i, 3]) for i in (3, 7))
        still = {"mirror": center, "mirror-filtered": dict(center, pixels=4, edge=8),
                 "mirror-empty": dict(absolute=0), "mirror-clipped": dict(absolute=0), "mirror-moved": right}
        motion = [left] * 12 + [center] * 20 + [right] * 22
        check_mirror(still, motion)
        for key in ("mirror-empty", "mirror-clipped", "mirror-filtered", "mirror-moved"):
            with self.subTest(key=key), self.assertRaises(ValueError):
                check_mirror({**still, key: center}, motion)
        for samples in (motion[::-1], motion[:12], [center] * 54, motion[:33] + [left] + motion[34:]):
            with self.assertRaises(ValueError):
                check_mirror(still, samples)

    def test_camera_and_source_visibility(self):
        center = dict(absolute=1, center=[5., 3.])
        hidden = dict(absolute=0)
        still = {"mirror": center, "mirror-tagged": center, "mirror-occluded": hidden,
                 "mirror-untagged": hidden, "mirror-range": hidden}
        motion = [dict(center, center=[7., 3.])] * 26 + [dict(center, center=[2., 3.])] * 28
        check_selection(still, motion)
        for key in ("mirror-occluded", "mirror-untagged", "mirror-range"):
            with self.assertRaises(ValueError):
                check_selection({**still, key: center}, motion)
        with self.assertRaises(ValueError):
            check_selection(still, motion[::-1])


if __name__ == "__main__":
    unittest.main()
