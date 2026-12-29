"""Synthetic per-light band and staged material checks."""

from io import BytesIO
import json
from pathlib import Path
import tempfile
import unittest

from PIL import Image

from tools.npr_room.room_relight import apply, encode, material_path
from tools.npr_room.room_toon_bands import DIFFUSE_SCALE, SURFACES, angular_ramp, plan


class BandTests(unittest.TestCase):
    def test_piecewise_cosine_preserves_average_and_split(self):
        for border in (.5, .56, .60, .68):
            with Image.open(BytesIO(angular_ramp(border))) as row:
                self.assertEqual(row.size, (256, 1))
                samples = [row.getpixel((i, 0)) for i in range(256)]
            self.assertEqual(len(set(samples)), 2)
            for i, pixel in enumerate(samples):
                self.assertEqual(pixel, (pixel[0],)*3 + (255,))
                self.assertEqual(pixel == samples[0], i/255 < border)
            self.assertAlmostEqual(sum(p[0] for p in samples)*DIFFUSE_SCALE/(255*256), .25, delta=.003)
        for invalid in (True, .49, .7, float("nan")):
            with self.assertRaisesRegex(ValueError, "range"):
                angular_ramp(invalid)

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        for identity in SURFACES:
            path = material_path(self.root, identity)
            path.parent.mkdir(exist_ok=True)
            profile = {"class": "generic", "schemaVersion": 2, "features": ["diffuse-ramp"],
                       "styleParameters": [1, 1, 0, 0], "diffuseRamp": {"texture": 1},
                       "shadowColorLut": {"texture": 2}, "nprDiffuse": dict(
                           schemaVersion=1, shadowScale=1, lightingInputs="host-scene-radiance",
                           shadowMask="none", baseAo="one", mainRamp=dict(schemaVersion=1, bias=0))}
            material = dict(extras=dict(azureRenderMaterial=profile), doubleSided=True,
                            pbrMetallicRoughness=dict(baseColorTexture=dict(index=0)))
            textures = {"0": dict(asset=identity+"-base", usage="albedo"),
                        "1": dict(asset="ramp", usage="linear"), "2": dict(asset="lut", usage="albedo")}
            path.write_bytes(encode(dict(surface=dict(materials=[material],
                textures=[dict(source=i) for i in range(3)]), textures=textures)))
            Path(str(path)+".azmeta").write_bytes(encode(dict(id=identity,
                dependencies=[t["asset"] for t in textures.values()])))

    def test_shared_skin_ramp_preserves_culling_and_rebinds_dependencies(self):
        changes = plan(self.root)
        self.assertEqual(len(changes), 10)
        apply(changes)
        self.assertFalse(plan(self.root))
        ramps = {}
        for identity, (kind, _) in SURFACES.items():
            p = material_path(self.root, identity)
            doc = json.loads(p.read_bytes())
            material, = doc["surface"]["materials"]
            self.assertTrue(material["doubleSided"])
            profile = material["extras"]["azureRenderMaterial"]
            self.assertEqual(profile["class"], kind)
            self.assertNotIn("nprDiffuse", profile)
            self.assertNotIn("shadowColorLut", profile)
            ramp = doc["textures"]["1"]["asset"]
            self.assertEqual(ramps.setdefault(kind, ramp), ramp)
            self.assertEqual(json.loads(Path(str(p)+".azmeta").read_bytes())["dependencies"],
                             sorted([identity+"-base", ramp]))
        self.assertNotEqual(ramps["skin"], ramps["fabric"])

    def test_refuses_unowned_texture_and_changed_dependencies(self):
        png = next(p for p in plan(self.root) if p.suffix == ".png")
        png.write_bytes(b"external")
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            plan(self.root)
        self.assertEqual(png.read_bytes(), b"external")
        png.unlink()
        key = next(iter(SURFACES))
        path = material_path(self.root, key)
        Path(str(path)+".azmeta").write_bytes(encode(dict(id=key, dependencies=[])))
        with self.assertRaisesRegex(ValueError, "layout"):
            plan(self.root)
