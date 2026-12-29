"""Exercise Room-specific field merging without private media."""

import hashlib
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

from tools.npr_room import room_relight as lighting


class RoomRelightTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.assets = Path(work.name)
        (self.assets / "room-visual-surfaces").mkdir()
        self.level = self.assets / "room.azurelevel"
        self.source = self.assets / lighting.CLOUDY_SOURCE
        self.source.parent.mkdir()
        cell = struct.pack("<32f", *([1.] * 28 + [0.] * 4))
        self.source.write_bytes(b"AZIV0002" + struct.pack("<4f3I", 0, 0, 0, 1, 2, 2, 2) + cell * 8)
        checksum = hashlib.sha256(self.source.read_bytes()).hexdigest()
        lock = patch.object(lighting, "CLOUDY_SHA256", checksum)
        lock.start()
        self.addCleanup(lock.stop)
        self.paper = lighting.material_path(self.assets, lighting.PAPER)
        self.props = lighting.material_path(self.assets, lighting.PROPS)
        self.hair = lighting.material_path(self.assets, lighting.HAIR)
        self.script = self.assets / "window-time.lua"
        self.script.write_bytes((
            f'local capturedFixtures = {{["{lighting.SHADE}"]={{"Night","Cloudy"}},'
            f'["{lighting.STAND}"]={{"Day","Sunset"}}}}\r\n-- unrelated script\r\n'
        ).encode())
        nodes = [
            {"id": lighting.PAPER_NODE, "name": "m_papers", "materialSlots": {lighting.SLOT: lighting.PROPS}},
            {"id": "book", "materialSlots": {lighting.SLOT: lighting.PROPS}},
            {"id": "heroine-jacket", "components": {"azure.animator": {"data": {"state": "writing"}}}},
            {"id": lighting.SHADE, "parentId": "lamp"},
            {"id": lighting.STAND, "parentId": "lamp"},
        ]
        for name, fields in lighting.GRADES.items():
            data = {key: values[0] for key, values in fields.items()}
            nodes.append({"id": "room-post-process-" + name, "components": {
                "azure.post-process": {"data": dict(data, priority=10)}}})
        lights = [
            {"id": "room-phase-night-unity-light-48864", "shape": {"type": "directional",
             "direction": [-.15085409266014052, -.9885281635915998, .007423780297469592]}},
            {"id": "room-phase-night-unity-light-48930", "color": [1, .77, .25]},
        ]
        variants = [{"activationNode": "source-weather-cloudy", "asset": "assets:/" + lighting.CLOUDY_SOURCE},
                    {"activationNode": "source-weather-night", "asset": "assets:/night.aziv"}]
        self.level.write_bytes(lighting.encode({"id": "room", "nodes": nodes, "lights": lights,
                                                "irradianceVolume": {"variants": variants},
                                                "renderSettings": {"shadowDistance": 100}}))
        for identity, name, alpha, color in (
            (lighting.PROPS, "mt_room_props", 0, [.68, .66, .64, 1]),
            (lighting.HAIR, "mt_Hair", .36, [1, 1, 1, 1]),
            (lighting.OUTFIT, "mt_Outfit", .13, [.76, .72, .72, 1]),
            (lighting.CHAIR, "mt_Chair", .34, [1, 1, 1, 1]),
            (lighting.BODY, "mt_Body", .1, [.7, .82, .94, 1]),
            (lighting.FACE, "mt_Face", .08, [.74, .84, 1, 1]),
            (lighting.DESK, "mt_desk_1", 0, [.66, .5, .38, 1]),
        ):
            path = lighting.material_path(self.assets, identity)
            profile = {"colorAdjustment": {"tint": [0, 0, 0, alpha], "brightness": 1.4 if name == "mt_Hair" else 1},
                       "nprDiffuse": {"lightingInputs": "host-scene-radiance"}, "styleParameters": [1, 1, 0, 0]}
            if name == "mt_Hair":
                profile["nprDiffuse"]["sceneBands"] = {
                    "schemaVersion": 1, "minimum": 0, "maximum": .85, "additionalWeight": .86, "unlitMix": .14}
            material = {"name": name, "pbrMetallicRoughness": {"baseColorFactor": color, "roughnessFactor": .5},
                        "extras": {"azureRenderMaterial": profile}}
            path.write_bytes(lighting.encode({"surface": {"materials": [material]}}))
            Path(str(path) + ".azmeta").write_bytes(lighting.encode({"id": identity, "dependencies": ["texture"]}))

    def test_merge_preserves_other_nodes_profiles_and_hardlinks(self):
        old = self.level.read_bytes()
        props = self.props.read_bytes()
        linked = self.assets / "other-session"
        linked.hardlink_to(self.hair)
        original_hair = linked.read_bytes()
        changes = lighting.plan(self.assets)
        self.assertEqual(self.level.read_bytes(), old)
        self.assertFalse(self.paper.exists())
        lighting.apply(changes)
        nodes = json.loads(self.level.read_bytes())["nodes"]
        self.assertEqual(nodes[0]["materialSlots"][lighting.SLOT], lighting.PAPER)
        self.assertEqual(nodes[1:3], json.loads(old)["nodes"][1:3])
        self.assertIn(b'{"Day","Sunset","Night","Cloudy"}', self.script.read_bytes())
        self.assertTrue(self.script.read_bytes().endswith(b"\r\n-- unrelated script\r\n"))
        self.assertEqual(nodes[-1]["components"]["azure.post-process"]["data"]["priority"], 10)
        self.assertEqual(self.props.read_bytes(), props)
        self.assertEqual(linked.read_bytes(), original_hair)
        self.assertNotEqual(self.hair.read_bytes(), original_hair)
        hair = json.loads(self.hair.read_bytes())["surface"]["materials"][0]["extras"]["azureRenderMaterial"]
        self.assertNotIn("sceneBands", hair["nprDiffuse"])
        self.assertEqual(hair["nprDiffuse"]["lightingInputs"], "host-scene-radiance")
        self.assertEqual(json.loads(Path(str(self.paper) + ".azmeta").read_bytes()),
                         {"id": lighting.PAPER, "dependencies": ["texture"]})
        self.assertEqual(lighting.plan(self.assets), {})

    def test_reject_unrelated_lamp_schedule(self):
        self.script.write_bytes(self.script.read_bytes().replace(b'"Night","Cloudy"', b'"Night"'))
        with self.assertRaisesRegex(ValueError, "fixture schedule"):
            lighting.plan(self.assets)

    def test_reject_foreign_shadow_response(self):
        self.hair.write_bytes(self.hair.read_bytes().replace(b'"maximum":0.85', b'"maximum":0.95'))
        with self.assertRaisesRegex(ValueError, "scene bands"):
            lighting.plan(self.assets)

    def test_indoor_probe_preserves_grid_header_confidence_and_night_selection(self):
        source = self.source.read_bytes()
        lighting.apply(lighting.plan(self.assets))
        result = (self.assets / lighting.CLOUDY_ROOM).read_bytes()
        self.assertEqual(source, self.source.read_bytes())
        self.assertEqual(result[:36], source[:36])
        for offset in range(36, len(result), 128):
            values = struct.unpack_from("<32f", result, offset)
            self.assertAlmostEqual(values[0], .12)
            self.assertAlmostEqual(values[3], .34)
            self.assertAlmostEqual(values[11], .33)
            self.assertAlmostEqual(values[19], .26)
            self.assertEqual(values[27:], (1, 0, 0, 0, 0))
        variants = json.loads(self.level.read_bytes())["irradianceVolume"]["variants"]
        self.assertEqual(variants[0]["asset"], "assets:/" + lighting.CLOUDY_ROOM)
        self.assertEqual(variants[1]["asset"], "assets:/night.aziv")

    def test_reject_another_source_probe(self):
        self.source.write_bytes(b"unexpected")
        with self.assertRaisesRegex(ValueError, "ambient probe"):
            lighting.plan(self.assets)

    def test_reject_foreign_paper_profile(self):
        self.paper.write_bytes(b"{}")
        with self.assertRaisesRegex(ValueError, "Conflicting paper"):
            lighting.plan(self.assets)
        self.assertEqual(self.paper.read_bytes(), b"{}")

    def test_concurrent_level_change_rolls_back_staged_surfaces(self):
        changes = lighting.plan(self.assets)
        original_hair = self.hair.read_bytes()
        original_script = self.script.read_bytes()
        self.level.write_bytes(b'{"id":"another-session"}')
        with self.assertRaisesRegex(ValueError, "Concurrent change"):
            lighting.apply(changes)
        self.assertFalse(self.paper.exists())
        self.assertEqual(self.hair.read_bytes(), original_hair)
        self.assertEqual(self.script.read_bytes(), original_script)
        self.assertEqual(json.loads(self.level.read_bytes())["id"], "another-session")
