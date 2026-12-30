"""Synthetic TextureImporter sources and external image sampling."""
from pathlib import Path
import sys
import tempfile
import unittest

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
