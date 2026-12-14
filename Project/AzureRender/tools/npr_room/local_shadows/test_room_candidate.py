"""Protect the two-file Room merge and its paired runtime."""
from copy import deepcopy
from pathlib import Path
import tempfile
import unittest

from .room_candidate import digest, merged_level, paired_files, stage


class RoomCandidateTest(unittest.TestCase):
    def setUp(self):
        self.config = dict(lamp="key", bounce="fill", box=dict(
            rows=[[1, 0, 0], [0, 1, 0], [0, 0, 1]], extent=[1, 1, 1], offset=[0, 0, 0]))
        self.config["roomCandidate"] = dict(fillSplit=dict(
            upperId="upper", normal=[0, 1, .5], offset=-.195, fade=.2, overlap=.26))
        self.base = dict(nodes=[
            dict(id="key", components={}),
            dict(id="fill", components={"azure.transform": dict(data=dict(translation=[0, 0, 0]))}),
            dict(id="prop", components={})],
            lights=[dict(id="fill", nodeId="fill", radius=1, shape=dict(type="point"),
                         intensity=0.24, enabled=False)])
        self.reviewed = deepcopy(self.base)
        self.reviewed["nodes"][2]["name"] = "unused"
        shadow = "azure.object-shadow"
        self.reviewed["nodes"][0]["components"][shadow] = dict(version=1, data=dict(atlasPage=8))
        self.reviewed["nodes"][1]["components"][shadow] = dict(version=1, data=dict(
            atlasPage=8, enabled=True, normalBias=.026, lightBias=.008, filterRadiusX=.375, filterRadiusY=.375))
        self.reviewed["lights"][0]["shape"] = dict(
            type="spot", direction=[0, -1, 0], innerCone=1.3, outerCone=1.5,
            influenceBox=dict(enabled=True, falloffThreshold=0,
                              worldToBox=[[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0]]))

    def test_only_fill_is_transferred(self):
        original = deepcopy(self.base)
        expected = deepcopy(self.base)
        expected["nodes"][1] = self.reviewed["nodes"][1]
        result = merged_level(self.base, self.reviewed, self.config)
        self.assertEqual(result["nodes"], expected["nodes"])
        lower, upper = result["lights"]
        self.assertEqual(upper["id"], "upper")
        for light, source in ((lower, self.reviewed["lights"][0]), (upper, self.base["lights"][0])):
            normalized = deepcopy(light)
            normalized["id"] = source["id"]
            normalized["shape"].pop("influenceBox")
            other = deepcopy(source)
            other["shape"].pop("influenceBox", None)
            self.assertEqual(normalized, other)
        self.assertEqual(self.base, original)
        with self.assertRaises(ValueError):
            merged_level(result, self.reviewed, self.config)

    def test_smooth_receiver_transition_and_shared_node(self):
        result = merged_level(self.base, self.reviewed, self.config)
        self.assertEqual([v["nodeId"] for v in result["lights"]], ["fill"] * 2)
        for y, z, expected in ((.1, 0, [0, 1]), (-.5, .2, [1, 0]), (-.295, .2, [.4225, .4225])):
            weights = []
            for light in result["lights"]:
                box = light["shape"]["influenceBox"]
                self.assertEqual(box["falloffThreshold"], .8)
                edge = max(abs(row[1] * y + row[2] * z + row[3]) for row in box["worldToBox"])
                weights.append(max(0, min(1, (1 - edge) / .1)) ** 2)
            for actual, target in zip(weights, expected, strict=True):
                self.assertAlmostEqual(actual, target)
        self.config["roomCandidate"]["fillSplit"]["upperId"] = "fill"
        with self.assertRaises(ValueError):
            merged_level(self.base, self.reviewed, self.config)

    def test_invalid_fade_or_overlap(self):
        for key, value in (("fade", 0), ("fade", 1.1), ("overlap", -.01), ("overlap", .4)):
            with self.subTest(key=key, value=value), self.assertRaisesRegex(ValueError, "transition"):
                config = deepcopy(self.config)
                config["roomCandidate"]["fillSplit"][key] = value
                merged_level(self.base, self.reviewed, config)

    def test_reject_changed_intensity_or_bias(self):
        for value in ("normalBias", "lightBias", "filterRadiusX", "filterRadiusY", "intensity"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                changed = deepcopy(self.reviewed)
                if value == "intensity":
                    changed["lights"][0][value] = 1
                else:
                    changed["nodes"][1]["components"]["azure.object-shadow"]["data"][value] = 0
                merged_level(self.base, changed, self.config)

    def test_reject_mismatched_resources_or_player(self):
        shader = "resources/shaders/light.spv"
        package = dict(player="player", files=[dict(target="player", sha256="exe"),
                                               dict(target=shader, sha256="spv")])
        pins = dict(player="exe", resources=digest({shader: "spv"}))
        self.assertEqual(paired_files(package, pins)[shader], "spv")
        for key in pins:
            with self.assertRaises(ValueError):
                paired_files(package, dict(pins, **{key: "changed"}))

    def test_reject_output_over_source_and_unknown_base(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            source = root / "base"
            source.mkdir()
            (source / ".project-lock.json").write_bytes(b"other")
            for output in (source, source / "candidate", root / "new"):
                with self.assertRaises(ValueError):
                    stage(source, root / "reviewed", root / "bundle", output)
            self.assertEqual(list(source.iterdir()), [source / ".project-lock.json"])
            self.assertFalse((root / "new").exists())
