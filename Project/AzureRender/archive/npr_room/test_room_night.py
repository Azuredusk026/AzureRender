"""Public fixtures for the Room night staging recipe. No private assets required."""

import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch

from tools.npr_room import room_night as night
from tools.npr_room.room_relight import apply, encode


class NightTests(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.assets = Path(root.name) / "assets"
        self.catalog = Path(root.name) / "catalog"
        (self.catalog / "media").mkdir(parents=True)
        data = b"fixture"
        texture_sha = night.digest(data)
        self.media = self.catalog / "media" / (texture_sha + ".png")
        self.media.write_bytes(data)
        (self.catalog / "image-catalog.json").write_bytes(encode({"slots": {night.SLOT: {"sha256": texture_sha}}}))
        cell = struct.pack("<32f", *range(32))
        self.probe = b"AZIV0002" + struct.pack("<4f3I", 0, 0, 0, 1, 2, 2, 2) + cell * 8
        self.write(night.NIGHT, self.probe)
        script = ('local authoredLightGroups = {["Day"]={"day"}, ["Night"]={"fill","'
                  + night.PAPER_LIGHT + '"}}\r\napply_sky(stored_sky("room-sky") or sequence[1])\r\n')
        self.script = self.write("window-time.lua", script.encode())
        level = {
            "id": "room",
            "lights": [{"id": night.PAPER_LIGHT, "nodeId": "anchor"},
                       {"id": "room-phase-night-unity-light-48876", "color": [.49, .66, 1], "intensity": .58}],
            "nodes": [
                {"id": "anchor", "components": {"azure.transform": {"data": {"translation": [3, 1, -2]}}}},
                {"id": "room-post-process-night", "components": {"azure.post-process": {"data": {
                    "tint": [.94, 1, 1.1], "gamma": [1, 1.035, 1.065], "lift": [.005, .009, .017]}}}},
                {"id": "character", "animation": "read"},
            ],
            "irradianceVolume": {"variants": [
                {"activationNode": "source-weather-cloudy", "asset": "assets:/cloudy.aziv"},
                {"activationNode": "source-weather-night", "asset": "assets:/" + night.NIGHT},
            ]},
        }
        self.level = self.write("room.azurelevel", encode(level))
        bands = {"additionalWeight": 1, "maximum": .85, "minimum": 0, "schemaVersion": 1, "unlitMix": 0}
        keyboard = {"pbrMetallicRoughness": {"baseColorFactor": [.36, .36, .4, 1]},
                    "extras": {"azureRenderMaterial": {"nprDiffuse": {"sceneBands": bands}}}}
        shade = {"name": "mt_desk_lamp", "extensions": {
            "KHR_materials_emissive_strength": {"emissiveStrength": 1.49803925}}}
        sources = {
            night.SCREEN: encode({"typeId": "azure.pbr"}),
            night.SCREEN + ".azmeta": encode({"dependencies": []}),
            night.KEYBOARD: encode({"surface": {"materials": [keyboard]}}),
            night.SHADE: encode({"materials": [shade, {"name": "stand"}]}),
        }
        for name, content in sources.items():
            self.write(name, content)
        signatures = {name: night.digest(content) for name, content in sources.items()}
        hashes = patch.multiple(night, PROBE_SHA=night.digest(self.probe), TEXTURE_SHA=texture_sha,
                                SOURCE_SHA=signatures)
        hashes.start()
        self.addCleanup(hashes.stop)

    def write(self, name, data):
        path = self.assets / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        return path

    def plan(self):
        return night.plan(self.assets, self.catalog)

    def test_preview_apply_repeat(self):
        raw = self.level.read_bytes()
        lua = self.script.read_bytes()
        linked = self.assets.parent / "original"
        linked.hardlink_to(self.level)
        changes = self.plan()
        self.assertEqual(len(changes), 10)
        self.assertEqual(self.level.read_bytes(), raw)
        self.assertFalse((self.assets / night.TEXTURE).exists())
        apply(changes)
        self.assertEqual(linked.read_bytes(), raw)
        self.assertEqual(self.plan(), {})
        scene = json.loads(self.level.read_bytes())
        self.assertEqual(scene["nodes"][2], {"id": "character", "animation": "read"})
        self.assertEqual(scene["lights"][-1]["nodeId"], scene["nodes"][-1]["id"])
        self.assertEqual(scene["lights"][-1]["id"], night.BOUNCE)
        self.assertEqual(scene["lights"][-1]["radius"], .71)
        self.assertEqual(scene["lights"][-1]["intensity"], 2.75)
        self.assertFalse(scene["lights"][-1]["enabled"])
        self.assertEqual(scene["irradianceVolume"]["variants"][1]["asset"], "assets:/" + night.INDOOR)
        self.assertEqual(scene["irradianceVolume"]["variants"][0]["asset"], "assets:/cloudy.aziv")
        self.assertEqual(self.script.read_bytes().count(night.BOUNCE.encode()), 1)
        self.assertEqual(self.script.read_bytes().replace(b',"room-phase-night-desk-bounce"', b""), lua)
        screen = json.loads((self.assets / night.SCREEN).read_bytes())
        meta = json.loads((self.assets / (night.SCREEN + ".azmeta")).read_bytes())
        self.assertEqual(meta["dependencies"], [screen["textures"]["0"]["asset"]])
        self.assertEqual(screen["textures"]["0"]["usage"], "emissive")
        self.assertEqual(screen["surface"]["materials"][0]["emissiveTexture"], {"index": 0})
        self.assertEqual((self.assets / night.TEXTURE).read_bytes(), self.media.read_bytes())
        key = json.loads((self.assets / night.KEYBOARD).read_bytes())["surface"]["materials"][0]
        self.assertEqual(key["pbrMetallicRoughness"]["baseColorFactor"], [.31, .178, .295, 1])
        self.assertNotIn("sceneBands", key["extras"]["azureRenderMaterial"]["nprDiffuse"])
        self.assertEqual(json.loads((self.assets / night.SHADE).read_bytes())["materials"][1], {"name": "stand"})

    def test_probe_preserves_other_coefficients_and_validity(self):
        output = night.indoor_probe(self.probe)
        self.assertEqual(output[:36], self.probe[:36])
        for start in range(36, len(output), 128):
            values = list(range(32))
            values[2:4], values[10:12], values[18:20] = [-.028, .138], [-.043, .213], [-.058, .299]
            self.assertEqual(output[start:start + 128], struct.pack("<32f", *values))
        with self.assertRaises(ValueError):
            night.indoor_probe(self.probe[:-1])

    def test_reject_wrong_group_and_duplicate_binding(self):
        lua = self.script.read_bytes()
        for bad in (lua.replace(b'"Night"', b'"Sunset"'), lua + lua, lua.replace(b'"fill",', b'"fill",,'),
                    lua.replace(b'"day"', b'"room-phase-night-desk-bounce"')):
            with self.subTest(script=bad), self.assertRaises(ValueError):
                night.schedule(bad)

    def test_reject_preexisting_light_changes(self):
        apply(self.plan())
        scene = json.loads(self.level.read_bytes())
        scene["lights"][-1]["intensity"] = 2
        self.level.write_bytes(encode(scene))
        with self.assertRaisesRegex(ValueError, "desk fill"):
            self.plan()

    def test_reject_texture_mismatch_and_destination_collision(self):
        self.media.write_bytes(b"wrong")
        with self.assertRaisesRegex(ValueError, "emission map"):
            self.plan()
        self.media.write_bytes(b"fixture")
        self.write(night.TEXTURE, b"other")
        with self.assertRaisesRegex(ValueError, "Conflicting night asset"):
            self.plan()

    def test_late_conflict_rolls_back_staged_files(self):
        raw = self.level.read_bytes()
        lua = self.script.read_bytes()
        changes = self.plan()
        self.write(night.SHADE, b"concurrent")
        with self.assertRaisesRegex(ValueError, "Concurrent change"):
            apply(changes)
        self.assertEqual(self.level.read_bytes(), raw)
        self.assertEqual(self.script.read_bytes(), lua)
        self.assertFalse((self.assets / night.TEXTURE).exists())
        self.assertEqual((self.assets / night.SHADE).read_bytes(), b"concurrent")


if __name__ == "__main__":
    unittest.main()
