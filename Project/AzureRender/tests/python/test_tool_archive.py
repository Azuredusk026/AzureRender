"""Check that legacy consumers and isolated commands resolve the same frozen sources."""
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


class ArchiveTests(unittest.TestCase):
    def isolated(self, *args):
        with tempfile.TemporaryDirectory() as cwd:
            return subprocess.run([sys.executable, "-I", "-B", *args], cwd=cwd,
                                  capture_output=True, text=True, timeout=30)

    def test_legacy_imports(self):
        script = """
from pathlib import Path
import sys
root = Path(sys.argv[1])
sys.path[:0] = [str(root / 'tools'), str(root)]
before = sys.path[:]
from tools.npr_room import room_frame_metrics
from endfield_native import spline_bake
from npr_room import room_frame_metrics as direct
assert Path(room_frame_metrics.__file__) == root / 'archive/npr_room/room_frame_metrics.py'
assert Path(direct.__file__) == Path(room_frame_metrics.__file__)
assert Path(spline_bake.__file__) == root / 'archive/endfield_native/spline_bake.py'
assert before == sys.path
from cli.assets.build_captured_spline_clips import tool_sources
sources = tool_sources()
assert len(sources) == 5 and all(p.is_file() for p in sources.values())
assert sources[str(Path('endfield_native/spline_bake.py'))] == Path(spline_bake.__file__)
from gpu_capture_prefix import state
sources = state(root / 'README.md', root / 'tests/python/test_tool_archive.py', [], {})['sources']
assert str(root / 'tools/gpu_capture_batch.py') in sources
assert str(root / 'archive/npr_room/room_frame_metrics.py') in sources
assert str(root / 'archive/endfield_native/spline_bake.py') in sources
"""
        result = self.isolated("-c", script, str(ROOT))
        self.assertEqual(result.returncode, 0, result.stderr)

    def test_blender_dependencies(self):
        folder = ROOT / "archive/blender"
        manifest = json.loads((folder / "sources.json").read_text(encoding="utf8"))
        expected = {"native_mesh_frames.py", "native_surface_colors.py", "native_surface_materials.py",
                    "export_scene_exchange.py", "bake_material_channels.py", "native_mesh_uvs.py"}
        self.assertEqual(set(manifest["files"]), expected)
        for name, digest in manifest["files"].items():
            with self.subTest(name=name):
                data = (folder / name).read_bytes().replace(b"\r\n", b"\n")
                self.assertEqual(hashlib.sha256(data).hexdigest(), digest)

    def test_isolated_command(self):
        launcher = str(ROOT / "archive/run.py")
        result = self.isolated(launcher, "endfield_native/prepare_atrium_controls.py", "--help")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--material-source", result.stdout)
        result = self.isolated(launcher, "npr_room/test_main_chapters_player.py", "--help")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--first-episode", result.stdout)
        result = self.isolated(launcher, "npr_room/room_parity_audit.py", "--help")
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("--installation", result.stdout)
        for path in ("../tools/check_module_boundaries.py", "run.py", "npr_room/recording-review.md"):
            with self.subTest(path=path):
                denied = self.isolated(launcher, path, "--help")
                self.assertNotEqual(denied.returncode, 0)
                self.assertIn("Expected a frozen Python entry", denied.stderr)


if __name__ == "__main__":
    unittest.main()
