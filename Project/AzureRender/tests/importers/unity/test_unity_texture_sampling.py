"""Synthetic TextureImporter sources and external image sampling."""
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

from PIL import Image

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))
from unity_source import Project
from unity_texture_sampling import image_key, sampling_options, source_sampling


class TextureSampling(unittest.TestCase):
    def test_point_bilinear_and_trilinear_select_different_mip_filters(self):
        for mode, spatial, mip in [(0, "nearest", "nearest"), (1, "linear", "nearest"), (2, "linear", "linear")]:
            with self.subTest(mode=mode):
                result = sampling_options({"filterMode": str(mode)}, "1")
                self.assertEqual(result, {"mipPolicy": "generate", "filter": spatial, "mipFilter": mip})

    def test_wrap_axes_disabled_anisotropy_and_mip_bias(self):
        result = sampling_options({"wrapU": 2, "wrapV": 1, "aniso": 0, "mipBias": "-.75"}, 0)
        self.assertEqual(result, {"wrapU": "mirror", "wrapV": "clamp", "anisotropy": 1,
                                  "mipBias": -.75, "mipPolicy": "none"})
        self.assertEqual(sampling_options({"wrapMode": 0}), {"wrapU": "repeat", "wrapV": "repeat"})
        self.assertEqual(sampling_options({"wrapU": -1, "filterMode": -1, "aniso": -1}), {})

    def test_rejects_unrepresentable_and_malformed_values(self):
        for key, value in [("wrapU", 3), ("wrapV", 1.5), ("filterMode", 4), ("filterMode", True),
                           ("aniso", 17), ("mipBias", "nan"), ("mipBias", -17), ("mipBias", {})]:
            with self.subTest(field=key), self.assertRaisesRegex(ValueError, key):
                sampling_options({key: value})
        with self.assertRaisesRegex(ValueError, "enableMipMap"):
            sampling_options({}, "2")
        with self.assertRaisesRegex(ValueError, "textureSettings"):
            sampling_options([])

    def source(self, filename, contents, meta):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        root = Path(temp.name)
        (root / "Assets").mkdir()
        path = root / "Assets" / filename
        path.write_text(contents)
        path.with_suffix(path.suffix + ".meta").write_text("guid: " + "d" * 32 + "\n" + meta)
        return source_sampling(Project(root), {"guid": "d" * 32, "fileID": "2800000"})

    def test_inline_texture2d_maps_serialized_sampler_without_assuming_a_mip_chain(self):
        data = ("--- !u!28 &2800000\nTexture2D:\n  m_MipCount: 1\n  m_TextureSettings:\n"
                "    m_FilterMode: 1\n    m_Aniso: 4\n    m_MipBias: 0.25\n    m_WrapU: 0\n    m_WrapV: 1\n")
        actual = self.source("Band.asset", data, "NativeFormatImporter: {}\n")
        self.assertEqual(actual, {"mipPolicy": "none", "filter": "linear", "mipFilter": "nearest",
                                  "anisotropy": 4, "mipBias": .25, "wrapU": "repeat", "wrapV": "clamp"})

    def test_no_sampling_fields_leaves_slot_color_and_sampling_ownership_unchanged(self):
        self.assertEqual(self.source("Empty.png", "", "TextureImporter:\n  mipmaps:\n    sRGBTexture: 0\n"), {})
        with self.assertRaisesRegex(ValueError, "Conflicting"):
            self.source("Conflict.png", "", "TextureImporter:\n  enableMipMap: 0\n  mipmaps:\n    enableMipMap: 1\n")

    def test_content_address_separates_aliases_and_reuses_equivalent_samplers(self):
        registry = {}
        digest = "a" * 64
        first = image_key(digest, ".png", {"filter": "linear", "mipPolicy": "none"}, registry)
        other = image_key(digest, ".png", {"filter": "linear", "mipPolicy": "generate"}, registry)
        self.assertEqual(first, ("image-" + digest[:20] + ".png", digest))
        self.assertNotEqual(first, other)
        self.assertEqual(image_key(digest, ".png", {"mipPolicy": "generate", "filter": "linear"}, registry), other)
        self.assertEqual(len(registry), 2)


class VariantSampling(unittest.TestCase):
    """The original renderer and skins can choose the same bytes with different samplers."""
    def setUp(self):
        from unity_equipment_assets import material_key
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.output = self.root / "published"
        self.output.mkdir()
        (self.root / "Assets").mkdir()
        self.mat = {"guid": "a" * 32, "fileID": 2100000}
        self.primary = self.asset(1, 0)
        self.emission = self.asset(2, 1)
        self.control = self.asset(3, 0)
        self.report = {"outputs": {}, "materials": [], "sourceMaterials": {"samplers": {}}}
        self.template = self.output / ("material-" + material_key(self.mat) + ".azurematerial")
        self.template.write_text(json.dumps({
            "surface": {"materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}],
                        "textures": [{"source": 0}]},
            "textures": {"0": {"asset": "placeholder", "usage": "linear"}}}))

    def asset(self, token, mip):
        path = self.root / "Assets" / f"view-{token}.png"
        guid = str(token) * 32
        Image.new("RGBA", (2, 2), (30, 60, 90, 255)).save(path)
        path.with_suffix(".png.meta").write_text(
            f"guid: {guid}\nTextureImporter:\n  mipmaps:\n    enableMipMap: {mip}\n"
            "  textureSettings:\n    filterMode: 1\n    aniso: 1\n")
        return {"guid": guid, "fileID": 2800000}

    def compiler(self):
        return SimpleNamespace(output=self.output, project=Project(self.root))

    def test_pair_of_slot_overrides_keeps_distinct_policies_and_reuses_equivalent_views(self):
        from unity_equipment_assets import SurfaceLibrary
        lib = SurfaceLibrary(self.compiler())
        skin = lib.material({"Material": self.mat, "MainTex": self.primary, "EmissionTex": self.emission})
        doc = json.loads((self.output / ("material-" + skin + ".azurematerial")).read_bytes())
        textures = doc["textures"]
        self.assertNotEqual(textures["0"]["asset"], textures["1"]["asset"])
        self.assertEqual(lib.image(self.control), textures["0"]["asset"])
        settings = [json.loads(path.read_bytes()) for path in self.output.glob("image-*.png.azmeta")]
        by_id = {s["id"]: s["settings"]["texture"]["mipPolicy"] for s in settings}
        self.assertEqual(by_id, {textures["0"]["asset"]: "none", textures["1"]["asset"]: "generate"})
        self.assertIn("placeholder", self.template.read_text())

    def test_legacy_static_skin_and_equipment_use_one_image_registry(self):
        from unity_equipment_assets import SurfaceLibrary
        from unity_outfits import _skin_material
        compiler = self.compiler()
        lib = SurfaceLibrary(compiler)
        main = lib.image(self.primary)
        skin = _skin_material(compiler, {"Material": self.mat, "MainTex": self.emission})
        record = json.loads((self.output / ("material-" + skin + ".azurematerial")).read_bytes())
        self.assertNotEqual(record["textures"]["0"]["asset"], main)
        self.assertEqual(record["textures"]["0"]["asset"], lib.image(self.emission))

    def test_static_skin_preserves_original_emission_when_the_main_slot_was_shared(self):
        from unity_outfits import _skin_material
        template = json.loads(self.template.read_bytes())
        template["surface"]["materials"][0]["emissiveTexture"] = {"index": 0}
        self.template.write_text(json.dumps(template))
        skin = _skin_material(self.compiler(), {"Material": self.mat, "MainTex": self.primary})
        doc = json.loads((self.output / ("material-" + skin + ".azurematerial")).read_bytes())
        surface = doc["surface"]["materials"][0]
        self.assertEqual(surface["emissiveTexture"]["index"], 0)
        self.assertEqual(doc["textures"]["0"]["asset"], "placeholder")
        self.assertEqual(surface["pbrMetallicRoughness"]["baseColorTexture"]["index"], 1)

    def test_variant_batch_reimports_only_metadata_on_a_change_to_the_sampler(self):
        from unity_equipment_assets import SurfaceLibrary
        from unity_surface_refresh import variant_images
        first = self.compiler()
        with variant_images(first, self.report):
            identifier = SurfaceLibrary(first).image(self.primary)
            self.assertFalse(list(self.output.glob("image-*.png")))
        initial, = self.output.glob("image-*.png")
        before = initial.read_bytes()
        self.asset(1, 1)
        second = self.compiler()
        with variant_images(second, self.report):
            self.assertEqual(SurfaceLibrary(second).image(self.primary), identifier)
        side = initial.with_suffix(".png.azmeta")
        options = json.loads(side.read_bytes())["settings"]["texture"]
        self.assertEqual(options["mipPolicy"], "generate")
        self.assertEqual(self.report["sourceMaterials"]["variantSamplers"], {initial.name: options})
        self.assertEqual(before, initial.read_bytes())
        self.assertEqual(len(self.report["outputs"]), 2)

    def test_external_edits_abort_all_pending_variant_image_writes(self):
        from unity_equipment_assets import SurfaceLibrary
        from unity_surface_refresh import variant_images
        c = self.compiler()
        with variant_images(c, self.report):
            SurfaceLibrary(c).image(self.primary)
        path, = self.output.glob("image-*.png.azmeta")
        changed = path.read_bytes() + b"\n"
        path.write_bytes(changed)
        c = self.compiler()
        with self.assertRaisesRegex(ValueError, "modified"):
            with variant_images(c, self.report):
                lib = SurfaceLibrary(c)
                lib.image(self.primary)
                lib.image(self.emission)
        self.assertEqual(path.read_bytes(), changed)
        self.assertEqual(len(list(self.output.glob("image-*.png"))), 1)

    def test_failed_collection_has_no_partial_sidecars(self):
        from unity_equipment_assets import SurfaceLibrary
        from unity_surface_refresh import variant_images
        c = self.compiler()
        with self.assertRaisesRegex(ValueError, "discard"):
            with variant_images(c, self.report):
                SurfaceLibrary(c).image(self.primary)
                raise ValueError("discard")
        self.assertFalse(list(self.output.glob("image-*")))
        self.assertEqual(self.report["outputs"], {})
