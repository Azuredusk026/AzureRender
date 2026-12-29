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

    def skin_pair(self, face_table):
        for asset in (portrait.FACE_RAMP, portrait.FACE_LUT):
            image = material_path(self.stage, asset).with_suffix(".png")
            image.write_bytes(b"fixture")
            Path(str(image) + ".azmeta").write_bytes(encode(dict(id=asset)))
        for face in (True, False):
            identity = FACE if face else portrait.BODY
            ramp = portrait.FACE_RAMP if face else portrait.BODY_RAMP
            lut = face_table if face else portrait.BODY_LUT
            path = material_path(self.stage, identity)
            light = dict(lightingInputs="host-scene-radiance")
            if face:
                light["sceneBands"] = dict(additionalWeight=.81, maximum=.8, minimum=0.,
                                           schemaVersion=1, unlitMix=.067)
            adjustment = dict(brightness=1.07 if face else .96,
                              tint=[.22, .28, .35, .06] if face else [.24, .12, .19, .04],
                              rim=dict(color=[.46, .36, .35 if face else .34],
                                       intensity=.045, width=.76 if face else .74))
            doc = self.document(dict(diffuseRamp=dict(texture=2), shadowColorLut=dict(texture=1),
                                     nprDiffuse=light, colorAdjustment=adjustment))
            surface, = doc["surface"]["materials"]
            surface["doubleSided"] = not face
            if not face:
                surface["pbrMetallicRoughness"]["baseColorFactor"] = [.95, .79, .88, 1]
            doc["textures"]["0"]["asset"] = "main-" + identity
            doc["textures"]["1"]["asset"] = lut
            doc["textures"]["2"] = dict(asset=ramp, usage="linear")
            path.write_bytes(encode(doc))
            Path(str(path) + ".azmeta").write_bytes(encode(dict(
                id=identity, dependencies=[lut, "main-" + identity, ramp])))

    def test_shared_skin_preserves_culling_and_original_albedos(self):
        for table in (portrait.FACE_LUT, str(portrait.VARIANT)):
            self.skin_pair(table)
            apply(portrait.plan(self.stage))
            self.assertEqual(portrait.plan(self.stage), {})
            profiles = []
            for identity in (FACE, portrait.BODY):
                path = material_path(self.stage, identity)
                doc = json.loads(path.read_bytes())
                surface, = doc["surface"]["materials"]
                self.assertEqual(surface["doubleSided"], identity == portrait.BODY)
                self.assertEqual(doc["textures"]["0"]["asset"], "main-" + identity)
                self.assertEqual(surface["pbrMetallicRoughness"]["baseColorFactor"], [1, .887, .89, 1])
                deps = json.loads(Path(str(path) + ".azmeta").read_bytes())["dependencies"]
                self.assertEqual(deps, [portrait.FACE_LUT, "main-" + identity, portrait.FACE_RAMP])
                profiles.append(surface["extras"]["azureRenderMaterial"])
            self.assertEqual(*profiles)
            self.assertNotIn("sceneBands", profiles[0]["nprDiffuse"])

    def test_skin_rejects_conflicting_inputs(self):
        self.skin_pair(portrait.FACE_LUT)
        with self.assertRaisesRegex(ValueError, "Choose"):
            portrait.plan(self.stage, ("skin", "face"))
        self.meta.write_bytes(encode(dict(id=FACE, dependencies=[])))
        with self.assertRaisesRegex(ValueError, "dependency"):
            portrait.plan(self.stage)
        material_path(self.stage, portrait.FACE_RAMP).with_suffix(".png").unlink()
        with self.assertRaisesRegex(ValueError, "texture"):
            portrait.plan(self.stage)

    def test_full_body_lighting_is_atomic_and_keeps_local_lights(self):
        self.skin_pair(portrait.FACE_LUT)
        parts = ("full-body",)
        with self.assertRaisesRegex(ValueError, "Choose"):
            portrait.plan(self.stage, (*parts, "face"))
        outfit = material_path(self.stage, portrait.OUTFIT)
        body = material_path(self.stage, portrait.BODY)
        for path, roughness in ((self.face, .5), (body, .82)):
            doc = json.loads(path.read_bytes())
            doc["surface"]["materials"][0]["pbrMetallicRoughness"]["roughnessFactor"] = roughness
            path.write_bytes(encode(doc))
        light = dict(lightingInputs="host-scene-radiance")
        hair = self.document(dict(nprDiffuse=light, colorAdjustment=dict(
            brightness=.9, rim=portrait.PALETTE[HAIR]["rim"][1])))
        self.hair.write_bytes(encode(hair))
        dress = self.document(dict(nprDiffuse=light, colorAdjustment=dict(
            brightness=.89, saturation=1.14, rim=dict(width=.78, intensity=.06))))
        dress["surface"]["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"] = [.86, .68, .82, 1]
        outfit.write_bytes(encode(dress))
        changes = portrait.plan(self.stage, parts)
        self.assertEqual(set(changes), {self.face, body, self.hair, outfit, Path(str(body)+".azmeta")})
        original = self.face.read_bytes()
        light["sceneBands"] = {"schemaVersion": 1}
        outfit.write_bytes(encode(dress))
        with self.assertRaisesRegex(ValueError, "per-light"):
            portrait.plan(self.stage, parts)
        self.assertEqual(self.face.read_bytes(), original)
        del light["sceneBands"]
        outfit.write_bytes(encode(dress))
        apply(changes)
        self.assertFalse(portrait.plan(self.stage, parts))
        for path in (self.face, body, self.hair, outfit):
            material = json.loads(path.read_bytes())["surface"]["materials"][0]
            profile = material["extras"]["azureRenderMaterial"]
            self.assertEqual(profile["nprDiffuse"], light)
            if path in (body, self.face):
                self.assertEqual(material["pbrMetallicRoughness"]["roughnessFactor"], .82)
                self.assertEqual(material["pbrMetallicRoughness"]["baseColorFactor"], [1., .84, .80, 1.])
            if path == outfit:
                self.assertEqual(profile["colorAdjustment"]["rim"], dict(width=.53, intensity=.035))

    def test_invalid_table_and_rim(self):
        for transform in (lambda x: x[..., 0], lambda x: x + 1, lambda x: x * np.nan):
            with self.assertRaises(ValueError):
                portrait.shadow_strip(16, transform)
        with self.assertRaises(ValueError):
            portrait.shadow_strip(1, lambda x: x)
        self.hair.write_bytes(encode(self.document({"colorAdjustment": {"rim": {"width": .42}}})))
        with self.assertRaisesRegex(ValueError, "rim"):
            portrait.plan(self.stage, ("face", "hair"))
        self.assertFalse(any(self.face.parent.glob("*.png*")))

    def test_rejects_wrong_palette_and_unknown_part(self):
        document = json.loads(self.face.read_bytes())
        document["surface"]["materials"][0]["pbrMetallicRoughness"]["baseColorFactor"][1] = .84
        self.face.write_bytes(encode(document))
        with self.assertRaisesRegex(ValueError, "palette"):
            portrait.plan(self.stage, ("face", "hair"))
        with self.assertRaisesRegex(ValueError, "Unknown"):
            portrait.plan(self.stage, ("other",))

    def test_independent_changes_and_material_dependencies(self):
        face = portrait.plan(self.stage, ("face",))
        hair = portrait.plan(self.stage, ("hair",))
        self.assertFalse(set(face) & set(hair))
        self.assertEqual(face | hair, portrait.plan(self.stage, ("face", "hair")))
        apply(face)
        self.assertEqual(hair, portrait.plan(self.stage, ("face", "hair")))
        binding = json.loads(self.face.read_bytes())["textures"]["1"]["asset"]
        self.assertEqual(json.loads(self.meta.read_bytes())["dependencies"], ["main", binding])
        apply(hair)
        self.assertFalse(portrait.plan(self.stage, ("face", "hair")))

    def test_rejects_stale_metadata_and_texture_collision(self):
        original = self.meta.read_bytes()
        self.meta.write_bytes(encode({"id": FACE, "dependencies": []}))
        with self.assertRaisesRegex(ValueError, "binding"):
            portrait.plan(self.stage, ("face", "hair"))
        self.meta.write_bytes(original)
        path = next(p for p in portrait.plan(self.stage, ("face", "hair")) if p.suffix == ".png")
        path.write_bytes(b"unrelated")
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            portrait.plan(self.stage, ("face", "hair"))
        self.assertEqual(path.read_bytes(), b"unrelated")

    def test_stale_rim_preserves_face_and_undoes_new_files(self):
        changes = portrait.plan(self.stage, ("face", "hair"))
        initial = self.face.read_bytes()
        self.hair.write_bytes(b"external edit")
        with self.assertRaisesRegex(ValueError, "Concurrent"):
            apply(changes)
        self.assertEqual(self.face.read_bytes(), initial)
        self.assertFalse(any(self.face.parent.glob("*.png*")))
        self.assertEqual(self.hair.read_bytes(), b"external edit")
