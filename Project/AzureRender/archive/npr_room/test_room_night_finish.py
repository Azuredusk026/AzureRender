"""Check the staged night palette on synthetic material and light documents."""

import json
from pathlib import Path
from tempfile import TemporaryDirectory
import unittest

from tools.npr_room.room_night import PAPER_LIGHT
from tools.npr_room.room_night_finish import PALETTE, plan
from tools.npr_room.room_relight import FACE, HAIR, apply, encode, material_path


class NightFinishTests(unittest.TestCase):
    def setUp(self):
        folder = TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.level = self.root / "room.azurelevel"
        self.level.write_bytes(encode({"lights": [
            {"id": "other", "color": [1, 1, 1]},
            {"id": PAPER_LIGHT, "color": [1, .67, .085], "intensity": 2.65},
        ], "nodes": [{"id": "independent"}]}))
        for identity, fields in PALETTE.items():
            path = material_path(self.root, identity)
            path.parent.mkdir(exist_ok=True)
            adjustment = {k: pair[0] for k, pair in fields.items() if k != "base"}
            base = fields["base"][0] if "base" in fields else [1] * 4
            material = {
                "pbrMetallicRoughness": {"baseColorFactor": base},
                "extras": {"azureRenderMaterial": {"colorAdjustment": adjustment}},
            }
            path.write_bytes(encode({"surface": {"materials": [material]}}))

    def test_preserves_other_inputs_and_repeats_cleanly(self):
        before = self.level.read_bytes()
        changes = plan(self.root)
        self.assertEqual(len(changes), 4)
        self.assertEqual(before, self.level.read_bytes())
        apply(changes)
        self.assertFalse(plan(self.root))
        expected = json.loads(before)
        expected["lights"][1]["color"] = [1, .61, .072]
        self.assertEqual(json.loads(self.level.read_bytes()), expected)
        hair = json.loads(material_path(self.root, HAIR).read_bytes())["surface"]["materials"][0]
        self.assertEqual(hair["extras"]["azureRenderMaterial"]["colorAdjustment"]["rim"]["width"], .58)

    def test_conflicting_light_leaves_materials_intact(self):
        face = material_path(self.root, FACE)
        before = face.read_bytes()
        level = json.loads(self.level.read_bytes())
        level["lights"][1]["color"] = [.5, .5, .5]
        self.level.write_bytes(encode(level))
        with self.assertRaisesRegex(ValueError, "color"):
            plan(self.root)
        self.assertEqual(face.read_bytes(), before)

    def test_external_edit_during_apply_rolls_back(self):
        face = material_path(self.root, FACE)
        before = face.read_bytes()
        changes = plan(self.root)
        self.level.write_bytes(b"external edit")
        with self.assertRaisesRegex(ValueError, "Concurrent"):
            apply(changes)
        self.assertEqual(face.read_bytes(), before)
        self.assertEqual(self.level.read_bytes(), b"external edit")
