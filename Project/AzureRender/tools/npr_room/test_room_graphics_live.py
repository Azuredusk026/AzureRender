"""Detached Room contract checks without GPU or writes to project assets."""

from pathlib import Path
import unittest
from unittest.mock import patch

from .room_graphics_live import media_source, preview, quality_evidence, verify_files
from .room_graphics_probe import sha


class RoomContractTests(unittest.TestCase):
    def test_preset_does_not_imply_rendering(self):
        profiles = {name: {"settings": {"MSAA": samples, "MainLightShadowmapResolution": size,
                                       "MainLightShadowsSupported": samples != 1, "ShadowCascadeCount": samples}}
                    for name, samples, size in (("Performant", 1, 256), ("Balanced", 2, 2048), ("HighFidelity", 4, 4096))}
        data = dict(rasterizationSamples=1, antiAliasing=1, antiAliasingPipeline="linear-display-spatial-v1",
                    multisampleRequested=False, multisampleFallback="")
        for i, expected in enumerate((0, 2048, 4096)):
            with self.subTest(i=i):
                status = quality_evidence(profiles, i, data)
                self.assertEqual(status["originalTargetSamples"], 1 << i)
                self.assertEqual(status["originalMainShadow"], expected)
                self.assertEqual(status["actualSamples"], 1)
                self.assertIsNone(status["effectiveMainShadow"])
                self.assertFalse(status["presetForwardedToRenderer"])
                self.assertFalse(status["fsr"])
        for invalid in (-1, 3, True, 1.0):
            with self.assertRaises(ValueError):
                quality_evidence(profiles, invalid, data)
        for change in (dict(multisampleRequested=True), dict(rasterizationSamples=4), dict(multisampleFallback="x"),
                       dict(antiAliasingPipeline="other"), dict(antiAliasing=4)):
            with self.assertRaises(ValueError):
                quality_evidence(profiles, 2, {**data, **change})

    def test_links_require_media_and_approved_digest(self):
        path = Path(__file__).resolve()
        digest = sha(path)
        roots = dict(local=path.parent)
        row = dict(mode="link", root="local", source=path.name, target="room/assets/sample.glb", sha256=digest)
        self.assertEqual(media_source("assets/sample.glb", digest, row, roots), path)
        for change in ({"mode": "copy"}, {"sha256": "0"}):
            self.assertIsNone(media_source("assets/sample.glb", digest, {**row, **change}, roots))
        for rel in ("assets/sample.lua", "assets/sample.glb.azmeta", "profile/file.png", "project.azureproject"):
            self.assertIsNone(media_source(rel, digest, dict(row, target="room/" + rel), roots))
        with self.assertRaises(ValueError):
            verify_files({path: "0"})
        with self.assertRaises(ValueError):
            media_source("assets/sample.glb", digest, dict(row, source="../npr_room/" + path.name), roots)

    def test_sample_scene_protection(self):
        project = dict(materialStencil=True, startupScene="assets:/boot.azurelevel")
        level = dict(renderSettings=dict(antiAliasing=1, renderer="sample"),
                     nodes=[dict(components={"azure.script": {}})] * 8 + [{}] * 608)
        variants = ((dict(project, materialStencil=False), level), (project, dict(level, nodes=level["nodes"][1:])),
                    (project, dict(level, renderSettings=dict(antiAliasing=4, renderer="sample"))))
        for entry, scene in variants:
            with self.assertRaises(ValueError):
                preview(entry, scene, "", "", "test")

    @patch("tools.npr_room.room_graphics_live.assemble_sampling_preview")
    def test_keyboard_conflict(self, assemble):
        entry = dict(materialStencil=True, startupScene="assets:/boot.azurelevel")
        level = dict(renderSettings=dict(antiAliasing=1, renderer="sample"),
                     nodes=[dict(components={"azure.script": {}})] * 8 + [{}] * 608)
        inputs = {"display-toggle": [], "settings-quality-high": [], "other": [291]}
        assemble.return_value = (dict(entry, runtime=dict(input=inputs)), level, "", "")
        with self.assertRaisesRegex(ValueError, "collision"):
            preview(entry, level, "", "", "test")


if __name__ == "__main__":
    unittest.main()
