from copy import deepcopy
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from PIL import Image

from tools.build_face_sdf import write_glb
from tools.npr_room.author_window_chime import author
from tools.npr_room.pbr_materials import pbr_document
from tools.npr_room.reference_inventory import digest


ENGINE = Path(__file__).resolve().parents[2]


class RoomCatalogAssemblyTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory(dir=ENGINE, prefix="room-catalog-test-")
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.room = ENGINE / "examples/npr-room"
        self.validator = Path(os.environ.get("AZURE_MATERIAL_VALIDATOR",
                              ENGINE / "build/ninja-msvc-release/AzureMaterialValidator.exe"))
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
        command = [sys.executable, "-B", "-X", "utf8", "-m", "tools.npr_room.assemble_room_window_catalog",
                   "--room", self.room, "--bindings", self.bindings, "--output", self.output]
        if self.manifest["schemaVersion"] == 2:
            command.extend(("--material-validator", self.validator))
        return subprocess.run(command, cwd=ENGINE, text=True, encoding="utf-8", capture_output=True, timeout=20)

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


    def add_material_fixture(self):
        if not self.validator.is_file():
            self.skipTest("Build AzureMaterialValidator to exercise native slot binding")
        model = self.inputs / "source.glb"
        author(model)
        self.manifest["schemaVersion"] = 2
        self.manifest["models"][0]["sha256"] = digest(model)
        source_ids = ["00000000-0000-4000-8000-000000000001", "00000000-0000-4000-8000-000000000002"]
        image_id = "00000000-0000-4000-8000-000000000003"
        instances = self.manifest["models"][0]["instances"]
        instances[0]["materialSlots"] = dict(zip(("name:Oxidized teal", "name:Copper"), source_ids, strict=True))
        material_dir = self.inputs / "native"
        material_dir.mkdir()
        self.manifest["materialAssets"] = []
        for label, asset_id in zip(("one.azurematerial", "two.azurematerial", "albedo.png"),
                                   [*source_ids, image_id], strict=True):
            path = material_dir / label
            if path.suffix == ".png":
                Image.new("RGBA", (2, 2), color=(220, 70, 30, 255)).save(path)
            else:
                document = pbr_document([1, 1, 1, 1], .7, 0, False, image_id)
                path.write_text(json.dumps(document), encoding="utf-8")
            sidecar = path.with_name(path.name + ".azmeta")
            sidecar.write_text(json.dumps({"schemaVersion": 1, "id": asset_id, "settings": {}}), encoding="utf-8")
            self.manifest["materialAssets"].append({
                "path": path.relative_to(self.inputs).as_posix(),
                "sha256": digest(path), "metadataSHA256": digest(sidecar),
            })

    def test_native_materials_bind_two_slots_on_one_instance(self):
        self.add_material_fixture()
        result = self.assemble()
        self.assertEqual(result.returncode, 0, result.stderr)
        receipt = json.loads(result.stdout)
        assets = self.output / "assets"
        for material in receipt["materialAssets"]:
            path = assets / material["asset"].removeprefix("assets:/")
            self.assertEqual(digest(path), material["sha256"])
            self.assertEqual(digest(path.with_name(path.name + ".azmeta")), material["metadataSHA256"])
        level = json.loads((assets / "room.azurelevel").read_bytes())
        left, right = (next(item for item in level["nodes"] if item["id"] == name)
                       for name in ("left-view", "right-view"))
        self.assertEqual(left["materialSlots"], self.manifest["models"][0]["instances"][0]["materialSlots"])
        self.assertNotIn("materialSlots", right)

    def test_failed_native_validation_keeps_output_absent(self):
        self.add_material_fixture()
        valid = self.manifest
        for problem, expected in (
            ("digest", "digest does not match"),
            ("outside", "relative material asset path"),
            ("sidecar dependency", "Unknown material asset dependency"),
            ("texture uuid", "Unregistered material texture UUID"),
            ("slot", "Unknown source material slot"),
            ("material uuid", "Unregistered material UUID"),
        ):
            with self.subTest(problem=problem):
                self.manifest = deepcopy(valid)
                materials = self.manifest["materialAssets"]
                slots = self.manifest["models"][0]["instances"][0]["materialSlots"]
                if problem == "digest":
                    materials[-1]["metadataSHA256"] = "0" * 64
                elif problem == "outside":
                    materials[-1]["path"] = "../albedo.png"
                elif problem == "sidecar dependency":
                    sidecar = self.inputs / "native/albedo.png.azmeta"
                    original = sidecar.read_bytes()
                    doc = json.loads(original)
                    doc["dependencies"] = ["assets:/missing.png"]
                    sidecar.write_text(json.dumps(doc), encoding="utf-8")
                    materials[-1]["metadataSHA256"] = digest(sidecar)
                elif problem == "texture uuid":
                    materials.pop()
                elif problem == "slot":
                    slots["name:missing"] = slots.pop("name:Copper")
                else:
                    slots["name:Copper"] = "00000000-0000-4000-8000-000000000009"
                run = self.assemble()
                if problem == "sidecar dependency":
                    sidecar.write_bytes(original)
                self.assertNotEqual(run.returncode, 0)
                self.assertIn(expected, run.stderr)
                self.assertFalse(self.output.exists())


if __name__ == "__main__":
    unittest.main()
