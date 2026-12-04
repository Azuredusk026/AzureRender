import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from tools.build_face_sdf import write_glb
from tools.npr_room.reference_inventory import digest


ENGINE = Path(__file__).resolve().parents[2]


class RoomCatalogAssemblyTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(dir=ENGINE, prefix="room-catalog-test-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.room = ENGINE / "examples/npr-room"
        self.inputs = self.root / "authored"
        self.inputs.mkdir()
        self.output = self.root / "mounted"
        self.bindings = self.inputs / "bindings.json"
        model = self.inputs / "source.glb"
        write_glb(model, {"asset": {"version": "2.0"}, "buffers": [{"byteLength": 4}],
                          "meshes": [{"primitives": []}], "animations": [{"name": "fixture"}]}, b"mesh")
        instances = [{"node": node, "translation": [2, 3, 4], "rotation": [0, 0, 0],
                      "scale": [1, 1, 1], "clip": 0} for node in ("left-view", "right-view")]
        self.manifest = {"schemaVersion": 1, "models": [{"id": "test-view", "path": model.name,
                         "sha256": digest(model), "instances": instances}],
                         "windows": [{"case": 91, "id": "test-view", "nodes": ["left-view", "right-view"]}]}

    def assemble(self):
        self.bindings.write_text(json.dumps(self.manifest), encoding="utf-8")
        return subprocess.run([sys.executable, "-B", "-X", "utf8", "-m", "tools.npr_room.assemble_room_window_catalog",
                               "--room", self.room, "--bindings", self.bindings, "--output", self.output],
                              cwd=ENGINE, text=True, encoding="utf-8", capture_output=True, timeout=20)

    def test_supplied_case_registers_shared_model_and_animation(self):
        run = self.assemble()
        self.assertEqual(run.returncode, 0, run.stderr)
        proof = json.loads(run.stdout)
        self.assertEqual(proof["views"][0]["case"], 91)
        layout = json.loads((self.output / "assets/room.azurelevel").read_bytes())
        added = {node["id"]: node for node in layout["nodes"] if node["id"] in proof["views"][0]["nodes"]}
        self.assertEqual(len(added), 2)
        self.assertEqual(len({node["resourceId"] for node in added.values()}), 1)
        self.assertTrue(all("azure.animator" in node["components"] for node in added.values()))
        script = (self.output / "assets/room-window.lua").read_text(encoding="utf-8")
        self.assertTrue(script.startswith("local room_window_catalog_additions = "))

    def test_rejected_catalog_keeps_project_output_absent(self):
        self.manifest["windows"].append({"case":91,"id":"other","nodes":["left-view"]})
        run = self.assemble()
        self.assertNotEqual(run.returncode, 0)
        self.assertIn("duplicate window case", run.stderr)
        self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
