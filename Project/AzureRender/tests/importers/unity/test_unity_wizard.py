"""Synthetic inventory, compiler events and public runtime input tracking."""
from pathlib import Path
import json
import shutil
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
COMPILER = HERE.parents[2] / "tools/importers/unity"
sys.path.insert(0, str(COMPILER))
from compile import compile_project
from unity_assembly_input import _revision, _compatible, _producers
from unity_runtime_files import RUNTIME
from wizard import scan


def fixture(destination):
    shutil.copytree(HERE / "fixture", destination)
    assets = destination / "Assets"
    for i, name in enumerate(("lilToon", "Universal Render Pipeline/Lit")):
        guid = str(i+7)*32
        (assets / f"{i}.shader.meta").write_text(f"guid: {guid}\n")
        (assets / f"{i}.shader").write_text(f'Shader "{name}" {{ }}\n')
        (assets / f"{i}.mat").write_text("--- !u!21 &2100000\nMaterial:\n"
                                        f"  m_Shader: {{fileID: 4800000, guid: {guid}}}\n")
    (assets / "hud.prefab").write_text("--- !u!223 &1\nCanvas: {}\n--- !u!224 &2\nRectTransform: {}\n")
    return destination


class WizardTest(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.source = fixture(self.root / "输入目录")
        self.events = []

    def on_progress(self, value, message):
        self.events.append((value, message))

    def test_asset_inventory_is_read_only_and_marks_unverified_shader(self):
        before = {p: p.read_bytes() for p in self.source.rglob("*") if p.is_file()}
        inventory = scan(self.root, self.on_progress)
        self.assertEqual(Path(inventory["root"]), self.source)
        self.assertEqual(inventory["skipped"], 0)
        groups = inventory["groups"]
        self.assertEqual([row["path"] for row in groups["scenes"]][:2],
                         ["Assets/Gallery.unity", "Assets/Mechanism.unity"])
        self.assertEqual([row["detail"].split()[0] for row in groups["materials"]], ["lilToon", "URP", "URP"])
        self.assertIn("候选", groups["materials"][-1]["detail"])
        self.assertEqual(len(groups["animations"]), 3)
        self.assertEqual(groups["ui"], [{"path": "Assets/hud.prefab", "detail": "1 Canvas · 1 RectTransform"}])
        self.assertEqual(before, {p: p.read_bytes() for p in self.source.rglob("*") if p.is_file()})

    def test_binary_and_invalid_material_are_diagnosed_individually(self):
        (self.source/"Assets/fail.unity").write_bytes(b"\xff")
        (self.source/"Assets/missing.mat").write_bytes(b"binary")
        result = scan(self.source, self.on_progress)
        self.assertEqual(result["skipped"], 2)
        self.assertFalse(any("fail" in row["path"] for row in result["groups"]["scenes"]))
        self.assertTrue(any("missing.mat" in text for _, text in self.events))

    def test_progress_preserves_manifest_and_does_not_overwrite(self):
        out = self.root/"输出"
        result = compile_project(self.source, "Assets/Mechanism.unity", out, True, progress=self.on_progress)
        self.assertEqual(json.loads((out/"unity-import.json").read_bytes()), result)
        self.assertGreater(len(self.events), 4)
        values = [v for v, _ in self.events]
        self.assertEqual(sorted(values), values)
        self.assertLessEqual(max(values), 1)
        with self.assertRaisesRegex(ValueError, "already exists"):
            compile_project(self.source, "Assets/Gallery.unity", out)
        self.assertEqual(json.loads((out/"unity-import.json").read_bytes()), result)

    def test_assembly_input_covers_all_public_scripts(self):
        self.assertFalse(list(COMPILER.rglob("*.lua")))
        revision = _revision()
        sources = {p.name for p in RUNTIME.glob("*.lua")}
        self.assertIn("unity_controls.lua", sources)
        self.assertIn("runtime_actor.lua", sources)
        self.assertEqual({name for name in revision if name.endswith(".lua")}, sources)
        for name in sources:
            self.assertFalse(_compatible(revision, {**revision, name:"changed"}, _producers(revision)))


if __name__ == "__main__":
    unittest.main()
