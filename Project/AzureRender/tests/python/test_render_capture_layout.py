"""Keep the GPU capture assertions in sync with the renderer's published versions."""

import engine_paths
from pathlib import Path
import re
import unittest

if __package__:
    from . import render_capture_layout as layout
else:
    import render_capture_layout as layout


class RenderCaptureLayoutTests(unittest.TestCase):
    def test_declared_versions(self):
        source = engine_paths.ROOT / "src"
        contracts = (
            ("assets/MaterialSurfaceProfile.hpp", "PackedMaterialSurfaceProfile",
             layout.MATERIAL_SURFACE_PROFILE_LAYOUT_VERSION),
            ("render/CameraViewDescriptor.hpp", "CameraViewDescriptor",
             layout.CAMERA_PROJECTION_LAYOUT_VERSION),
        )
        for header, name, expected in contracts:
            with self.subTest(header=header):
                text = (source / header).read_text(encoding="utf-8")
                version = re.search(
                    rf"\b{name}\s*\{{[^}}]*?\bkLayoutVersion\s*=\s*(\d+)\s*;", text)
                self.assertIsNotNone(version, f"Missing layout version in {name}")
                self.assertEqual(expected, int(version.group(1)))


if __name__ == "__main__":
    unittest.main()
