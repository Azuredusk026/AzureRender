import copy
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zlib

from . import atrium_sun_probe as sun


class VisibilityTests(unittest.TestCase):
    def setUp(self):
        space = tempfile.TemporaryDirectory()
        self.addCleanup(space.cleanup)
        self.root = Path(space.name)
        light = struct.pack("<8f", 0, -1, 0, 0, .25, .5, 1, 0)
        mode = struct.pack("<5I", 0, 0, 0, 0, 1)
        patches = patch.multiple(sun, PIXELS=4, LIGHT_CONSTANTS=sun.sha(light),
                                 SELECTOR=sun.sha(mode), ASSEMBLY=sun.sha(b"reference"))
        patches.start()
        self.addCleanup(patches.stop)
        self.key = dict(id="native-environment-key", enabled=True, color=[.25, .5, 1],
                        intensity=1, shape=dict(type="directional", direction=[0, -1, 0],
                        receivers=dict(schemaVersion=1, characters=False, surfaces=True)))
        self.scene = dict(lights=[dict(id="portrait", intensity=3), self.key])
        plane = bytes((0, 255)) * 4
        self.report = dict(frame=3534, warnings=[], status="passed", usage=[], events={})
        for event in (8879, 8890, 8912, 8927, 8944):
            writer = event < 8912
            self.report["usage"].append([event, "ResourceUsage." +
                                         ("ColorTarget" if writer else "PS_Resource")])
            mask = dict(channels=[{"0": 4}, {"255": 4}], bytes=8, digest=sun.sha(plane))
            if event <= 8912:
                mask["file"] = self.record(f"{event}-visibility.rg8.z", zlib.compress(plane))
            shader = dict(binary=sun.LIGHT_PROGRAM,
                          resources={"8": ["15745", "R8G8_UNORM", 2560, 1440, 1]})
            if event == 8912:
                shader.update(program=self.record("8912-ps.txt", b"reference"), buffers={
                    "3": self.record("8912-ps3.cb", light), "4": self.record("8912-ps4.cb", mode)})
            self.report["events"][str(event)] = dict(
                targets=["ResourceId::15745"] if writer else [], shadow=mask,
                stages={f"{event}-ps": shader})

    def record(self, name, data):
        (self.root / name).write_bytes(data)
        return [name, len(data), sun.sha(data)]

    def apply(self):
        (self.root / "receipt.json").write_text(json.dumps(self.report), encoding="utf8")
        return sun.derive(self.scene, self.root)

    def test_only_surface_energy_changes(self):
        before = copy.deepcopy(self.scene)
        expected = copy.deepcopy(before)
        expected["lights"][1]["intensity"] = 0
        result, evidence = self.apply()
        self.assertEqual(before, self.scene)
        self.assertEqual(result, expected)
        self.assertEqual(evidence["intensity"], 1)
        self.assertEqual(evidence["radiance"], [.25, .5, 1])

    def test_mixed_or_reversed_visibility(self):
        for values in [(0, 255, 1, 255), (255, 0, 255, 0), (0, 254, 0, 255)]:
            with self.assertRaises(ValueError):
                sun.zero_term(zlib.compress(bytes(values)), 2)

    def test_partial_extra_or_oversized_stream(self):
        data = zlib.compress(bytes((0, 255)) * 2)
        for stream in [data[:-1], data + data, zlib.compress(bytes(5000))]:
            with self.assertRaises(ValueError):
                sun.zero_term(stream, 2)

    def test_overstated_coverage(self):
        self.report["events"]["8912"]["shadow"]["file"] = self.record(
            "8912-visibility.rg8.z", zlib.compress(bytes((0, 255)) * 3 + bytes((1, 255))))
        self.assertRaises(ValueError, self.apply)

    def test_shader_or_constant_mismatch(self):
        stage = self.report["events"]["8912"]["stages"]["8912-ps"]
        stage["program"] = self.record("8912-ps.txt", b"changed")
        self.assertRaises(ValueError, self.apply)
        stage["program"] = self.record("8912-ps.txt", b"reference")
        stage["buffers"]["4"] = self.record("8912-ps4.cb", bytes(20))
        self.assertRaises(ValueError, self.apply)

    def test_wrong_writer_and_reader(self):
        event = self.report["events"]["8890"]
        event["targets"] = []
        self.assertRaises(ValueError, self.apply)
        event["targets"] = ["ResourceId::15745"]
        self.report["events"]["8944"]["stages"]["8944-ps"]["resources"]["8"][0] = "other"
        self.assertRaises(ValueError, self.apply)

    def test_additional_use(self):
        self.report["usage"].append([9000, "ResourceUsage.ColorTarget"])
        self.assertRaises(ValueError, self.apply)

    def test_direction_color_receiver_and_identity(self):
        self.key["shape"]["direction"][1] = 1
        self.assertRaises(ValueError, self.apply)
        self.key["shape"]["direction"][1] = -1
        self.key["intensity"] = .5
        self.assertRaises(ValueError, self.apply)
        self.key["intensity"] = 1
        self.key["shape"]["receivers"]["characters"] = True
        self.assertRaises(ValueError, self.apply)
        self.key["shape"]["receivers"]["characters"] = False
        self.scene["lights"].append(self.key)
        self.assertRaises(ValueError, self.apply)

    def test_file_must_be_the_bound_attachment(self):
        self.report["events"]["8890"]["shadow"]["file"][0] = "8879-visibility.rg8.z"
        self.assertRaises(ValueError, self.apply)
