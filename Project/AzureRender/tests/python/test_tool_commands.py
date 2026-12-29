"""Public scripts, canonical imports and installed commands share the same implementation."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from engine_paths import ROOT, TOOLS


class ToolCommandTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory(prefix="Azure command ")
        self.addCleanup(directory.cleanup)
        self.cwd = Path(directory.name)

    def isolated(self, *command):
        result = subprocess.run([sys.executable, "-I", "-B", *command], cwd=self.cwd,
                                text=True, capture_output=True, timeout=30)
        self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def check_command(self, group, name):
        old = TOOLS / (name + ".py")
        canonical = TOOLS / "cli" / group / old.name
        expected = self.isolated(canonical, "--help")
        self.assertIn("usage:", expected)
        self.assertEqual(self.isolated(old, "--help"), expected)

    def test_asset_command(self):
        self.check_command("assets", "create_playable_project")
        command = TOOLS / "cli/assets/create_physics_project.py"
        project = self.cwd / "Door project"
        self.isolated(command, "--output", project, "--mechanism", "door")
        source = ROOT / "assets_public/scene_inspector/assets/cube.gltf"
        self.assertEqual((project / "assets/cube.gltf").read_bytes(), source.read_bytes())
        report = json.loads((project / "provenance.json").read_text(encoding="utf8"))
        self.assertEqual(ROOT / report["generator"], command)
        self.assertEqual(report["mechanism"], "door")

    def test_asset_preparation_entry_points(self):
        self.check_command("assets", "prepare_fbx_tool")
        for name in ("compile_native_ray_reference", "compile_projected_reflection"):
            result = self.isolated(TOOLS / "cli/assets" / (name + ".py"), "--help")
            self.assertIn("--output", result)
        # A public import must never download the SDK or start the compiler.
        import prepare_fbx_tool
        from cli.assets import prepare_fbx_tool as fbx
        self.assertIs(prepare_fbx_tool, fbx)
        self.assertEqual(set(fbx.FILES), {"ufbx.h", "ufbx.c"})

    def test_installed_shader_tools(self):
        import shutil
        installed = self.cwd / "share/AzureRender/tools"
        installed.mkdir(parents=True)
        shutil.copyfile(TOOLS / "spirv_layout.py", installed / "spirv_layout.py")
        for name in ("compile_shader_module", "generate_shader_types"):
            self.check_command("assets", name)
            target = installed / (name + ".py")
            shutil.copyfile(TOOLS / "cli/assets" / target.name, target)
            self.assertIn("usage:", self.isolated(target, "--help"))

        description = self.cwd / "layout.json"
        description.write_text(json.dumps({"schemaVersion": 1, "types": [
            {"name": "Probe", "size": 4, "alignment": 4, "fields": [
                {"name": "x", "type": "float32", "offset": 0, "default": 0}]}]}), encoding="utf8")
        cpp, slang = self.cwd / "probe.hpp", self.cwd / "probe.slang"
        args = ("--description", description, "--cpp", cpp, "--slang", slang)
        self.isolated(installed / "generate_shader_types.py", *args)
        self.isolated(TOOLS / "cli/assets/generate_shader_types.py", *args, "--check")
        self.assertIn("offsetof(Probe, x)", cpp.read_text(encoding="utf8"))
        self.assertIn("public float x;", slang.read_text(encoding="utf8"))

    def test_public_file_loaders_reuse_the_material_converter(self):
        import importlib.util
        import runpy
        from cli.assets import convert_material_semantics as converter

        name = "azure_external_material_reader"
        command = TOOLS / "convert_material_semantics.py"
        spec = importlib.util.spec_from_file_location(name, command)
        alias = importlib.util.module_from_spec(spec)
        self.assertNotIn(name, sys.modules)
        spec.loader.exec_module(alias)
        self.assertIs(alias.describe, converter.describe)
        self.assertNotIn(name, sys.modules)
        exported = runpy.run_path(str(command))
        self.assertIs(exported["read_asset"], converter.read_asset)
        self.assertEqual(exported["__file__"], str(command))

    def test_asset_module_identity(self):
        from cli.assets import create_playable_project as assets
        import create_playable_project as old
        import tools.create_playable_project as qualified
        self.assertIs(old, assets)
        self.assertIs(qualified, assets)
        self.assertEqual(assets.SOURCE, ROOT / "assets_public")


if __name__ == "__main__":
    unittest.main()
