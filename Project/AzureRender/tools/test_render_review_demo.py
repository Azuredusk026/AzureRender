"""Validate the public scene without any asset pack or graphics device."""

import argparse
import base64
import json
import math
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

GENERATOR = Path(__file__).resolve().parents[1] / "examples/render-only/create_demo.py"
PLAYER = None


class DemoTests(unittest.TestCase):
    def test_standalone_project_and_winding(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory) / "星轨 demo"
            command = [sys.executable, "-B", str(GENERATOR), str(root)]
            subprocess.run(command, check=True)
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            project = json.loads((root / "project.azureproject").read_bytes())
            self.assertEqual(project["runtime"]["systems"], [])
            level = json.loads((root / "assets/orbit.azurelevel").read_bytes())
            self.assertGreaterEqual(len(level["lights"]), 3)
            for light in level["lights"]:
                shape = light.get("shape", {})
                if shape.get("type") == "directional":
                    self.assertAlmostEqual(math.hypot(*shape["direction"]), 1.0)
            model = json.loads((root / "assets/orbit.gltf").read_bytes())
            blob = base64.b64decode(model["buffers"][0]["uri"].split(",")[1], validate=True)
            self.assertEqual(len(blob), model["buffers"][0]["byteLength"])

            def values(index, fmt):
                accessor = model["accessors"][index]
                view = model["bufferViews"][accessor["bufferView"]]
                start = view["byteOffset"]
                data = list(struct.iter_unpack("<" + fmt, blob[start:start + view["byteLength"]]))
                self.assertEqual(len(data), accessor["count"])
                return data

            total = 0
            for part in model["meshes"][0]["primitives"]:
                points = values(part["attributes"]["POSITION"], "3f")
                normals = values(part["attributes"]["NORMAL"], "3f")
                self.assertEqual(len(points), len(normals))
                self.assertTrue(all(abs(math.hypot(*n) - 1) < 1e-5 for n in normals))
                indices = [x for x, in values(part["indices"], "I")]
                self.assertEqual(len(indices) % 3, 0)
                for a, b, c in zip(*[iter(indices)] * 3):
                    x, y, z = (i - j for i, j in zip(points[b], points[a]))
                    u, v, w = (i - j for i, j in zip(points[c], points[a]))
                    area = (y*w - z*v, z*u - x*w, x*v - y*u)
                    self.assertGreater(sum(i*j for i, j in zip(area, normals[a])), 0)
                total += len(indices) // 3
            self.assertTrue(1000 < total < 100000, total)
            if PLAYER:
                moved = root.rename(root.with_name("moved orbit"))
                subprocess.run([PLAYER, "--project", moved / "project.azureproject", "--check-project"],
                               cwd=moved, check=True, timeout=60)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path)
    options, remaining = parser.parse_known_args()
    if options.player:
        PLAYER = options.player.resolve(strict=True)
    unittest.main(argv=[sys.argv[0], *remaining])
