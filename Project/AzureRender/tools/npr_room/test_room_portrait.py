"""Synthetic checks for an sRGB strip sampled in linear light."""

from io import BytesIO
import json
from pathlib import Path
import tempfile
import unittest

import numpy as np
from PIL import Image

from tools.npr_room import room_portrait as portrait
from tools.npr_room.room_relight import HAIR, FACE, apply, encode, material_path


class PortraitTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.stage = Path(folder.name)
        self.face = material_path(self.stage, FACE)
        self.face.parent.mkdir()
        self.hair = material_path(self.stage, HAIR)
        self.meta = Path(str(self.face) + ".azmeta")
        self.meta.write_bytes(encode({"id": FACE, "dependencies": ["main", portrait.FACE_LUT]}))
        self.face.write_bytes(encode(self.document({"shadowColorLut": {"texture": 1},
                                                    "colorAdjustment": {"brightness": 1.07}})))
        rim = {"width": .58, "color": [.10, .56, 1], "intensity": .43}
        self.hair.write_bytes(encode(self.document({"colorAdjustment": {"rim": rim}})))

    @staticmethod
    def document(profile):
        material = {"extras": {"azureRenderMaterial": profile},
                    "pbrMetallicRoughness": {"baseColorFactor": [1, 1, .93, 1]}}
        return {"surface": {"materials": [material]},
                "textures": {"0": {"asset": "main"}, "1": {"asset": portrait.FACE_LUT, "usage": "albedo"}}}

    def test_strip_coordinates_and_response(self):
        with Image.open(BytesIO(portrait.shadow_table())) as image:
            cube = np.asarray(image)
        self.assertEqual(cube.shape, (32, 1024, 4))
        self.assertTrue(np.all(cube[..., 3] == 255))
        for red, green, blue in [(0, 0, 0), (31, 31, 31), (19, 5, 12), (7, 22, 26), (30, 27, 23)]:
            encoded = np.array([red, green, blue]) / 31
            linear = np.where(encoded <= .04045, encoded / 12.92, ((encoded + .055) / 1.055)**2.4)
            sampled = cube[green, blue * 32 + red, :3] / 255
            decoded = np.where(sampled <= .04045, sampled / 12.92, ((sampled + .055) / 1.055)**2.4)
            np.testing.assert_allclose(decoded, portrait.response(linear), atol=.0045)
        colors = np.array([[.07, .08, .1], [.72, .72, .72], [1., .85, .6]])
        gain = portrait.response(colors) / colors
        np.testing.assert_allclose(gain[0], gain[2])
        self.assertTrue(np.all(gain[1] < gain[0]))
        self.assertGreater(gain[1, 2], gain[1, 0])

    def test_invalid_table_and_rim(self):
        for transform in (lambda x: x[..., 0], lambda x: x + 1, lambda x: x * np.nan):
            with self.assertRaises(ValueError):
                portrait.shadow_strip(16, transform)
        with self.assertRaises(ValueError):
            portrait.shadow_strip(1, lambda x: x)
        self.hair.write_bytes(encode(self.document({"colorAdjustment": {"rim": {"width": .42}}})))
        with self.assertRaisesRegex(ValueError, "rim"):
            portrait.plan(self.stage)
        self.assertFalse(any(self.face.parent.glob("*.png*")))

    def test_rejects_wrong_palette_and_unknown_part(self):
        document = json.loads(self.face.read_bytes())
        document["surface"]["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][1] = .84
        self.face.write_bytes(encode(document))
        with self.assertRaisesRegex(ValueError, "palette"):
            portrait.plan(self.stage)
        with self.assertRaisesRegex(ValueError, "Unknown"):
            portrait.plan(self.stage, ("other",))

    def test_independent_changes_and_material_dependencies(self):
        face = portrait.plan(self.stage, ("face",))
        hair = portrait.plan(self.stage, ("hair",))
        self.assertFalse(set(face) & set(hair))
        self.assertEqual(face | hair, portrait.plan(self.stage))
        apply(face)
        self.assertEqual(hair, portrait.plan(self.stage))
        binding = json.loads(self.face.read_bytes())["textures"]["1"]["asset"]
        self.assertEqual(json.loads(self.meta.read_bytes())["dependencies"], ["main", binding])
        apply(hair)
        self.assertFalse(portrait.plan(self.stage))

    def test_rejects_stale_metadata_and_texture_collision(self):
        original = self.meta.read_bytes()
        self.meta.write_bytes(encode({"id": FACE, "dependencies": []}))
        with self.assertRaisesRegex(ValueError, "binding"):
            portrait.plan(self.stage)
        self.meta.write_bytes(original)
        path = next(p for p in portrait.plan(self.stage) if p.suffix == ".png")
        path.write_bytes(b"unrelated")
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            portrait.plan(self.stage)
        self.assertEqual(path.read_bytes(), b"unrelated")

    def test_stale_rim_preserves_face_and_undoes_new_files(self):
        changes = portrait.plan(self.stage)
        initial = self.face.read_bytes()
        self.hair.write_bytes(b"external edit")
        with self.assertRaisesRegex(ValueError, "Concurrent"):
            apply(changes)
        self.assertEqual(self.face.read_bytes(), initial)
        self.assertFalse(any(self.face.parent.glob("*.png*")))
        self.assertEqual(self.hair.read_bytes(), b"external edit")
