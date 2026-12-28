import base64
import copy
from pathlib import Path
import sys
import unittest

import numpy as np

TOOLS = Path(__file__).resolve().parents[3] / "tools" / "importers" / "unity"
sys.path.insert(0, str(TOOLS))

from unity_mesh import Model


def rig():
    return {"nodes": [{"name": "rig", "children": [1]},
                      {"name": "joint", "children": [2, 3]},
                      {"name": "left"}, {"name": "right", "mesh": 0}],
            "meshes": [{"primitives": []}], "materials": [{"name": "mat"}],
            "accessors": [{"bufferView": 0}], "bufferViews": [{"buffer": 0, "byteLength": 4}],
            "buffers": [{"uri": "base.bin", "byteLength": 4}], "animations": [{"name": "idle"}]}


def prop():
    model = Model()
    model.data["nodes"] = [{"name": "prop", "mesh": 0}]
    model.data["materials"] = [{"name": "silk", "pbrMetallicRoughness": {"baseColorTexture": {"index": 0}}}]
    model.data["images"] = [{"uri": "silk.png"}]
    model.data["textures"] = [{"source": 0}]
    positions = model.accessor([[0, 0, 0], [1, 0, 0], [0, 1, 0]], "VEC3")
    indices = model.accessor([0, 1, 2], "SCALAR", 5123)
    model.data["meshes"] = [{"primitives": [{"attributes": {"POSITION": positions},
                                            "indices": indices, "material": 0}]}]
    return model.finish()


class RigChoiceTests(unittest.TestCase):
    def test_rigid_prop_uses_existing_joint_and_new_material_slot(self):
        from unity_rig_choices import mount_surface
        item, model = prop(), rig()
        before = copy.deepcopy(item)
        slots = mount_surface(model, 2, item, {"unity-slot-0": "silk-asset"})
        self.assertEqual(model["nodes"][2]["mesh"], 1)
        self.assertEqual(model["nodes"][1]["children"], [2, 3])
        primitive = model["meshes"][1]["primitives"][0]
        self.assertEqual(primitive, {"attributes": {"POSITION": 1}, "indices": 2, "material": 1})
        self.assertEqual(model["bufferViews"][2]["buffer"], 1)
        self.assertEqual(model["accessors"][2]["bufferView"], 2)
        self.assertEqual(model["materials"][1]["extras"]["azureSlotId"], "unity-slot-1")
        self.assertEqual(slots, {"unity-slot-1": "silk-asset"})
        self.assertEqual(item, before)
        with self.assertRaisesRegex(ValueError, "occupied"):
            mount_surface(model, 2, item, {"unity-slot-0": "silk-asset"})

    def test_opacity_choices_switch_both_directions_without_mutating_base(self):
        from unity_rig_choices import add_choice_layer
        model = rig()
        graph = {"schemaVersion": 7, "parameters": [], "graphLayers": [{"id": "existing"}]}
        add_choice_layer(model, graph, "accessory", [2, 3, None], 1)
        layer = graph["graphLayers"][1]
        self.assertEqual(layer["blendMode"], "override")
        self.assertEqual(len(layer["graph"]["transitions"]), 6)
        self.assertEqual(graph["parameters"], [{"name": "accessory", "type": "int", "default": 1}])
        self.assertEqual(model["animations"][0], {"name": "idle"})
        self.assertEqual(model["nodes"][3]["extensions"]["AZURE_node_opacity"]["opacity"], 0)
        self.assertEqual(model["buffers"][0]["uri"], "base.bin")
        for number, choice in enumerate((2, 3, None), start=1):
            clip = model["animations"][number]
            self.assertEqual(len(clip["channels"]), 1)
            self.assertGreaterEqual(clip["channels"][0]["target"]["node"], 4)
            tracks = clip["extensions"]["AZURE_node_opacity"]["channels"]
            self.assertEqual([track["node"] for track in tracks], [2, 3])
            for track in tracks:
                sampler = clip["samplers"][track["sampler"]]
                self.assertEqual(sampler["interpolation"], "STEP")
                view = model["bufferViews"][model["accessors"][sampler["output"]]["bufferView"]]
                raw = base64.b64decode(model["buffers"][view["buffer"]]["uri"].split(",")[1])
                values = np.frombuffer(raw, "<f4", 2, view["byteOffset"]).tolist()
                self.assertEqual(values, [float(choice == track["node"])] * 2)
        with self.assertRaises(ValueError):
            add_choice_layer(model, graph, "accessory", [2, 3], 2)

    def test_skin_variants_keep_only_one_active_and_reapply_without_duplicates(self):
        from unity_outfits import apply_skins
        source = {"id": "m", "parentId": "t", "name": "Cup", "resourceId": "cup",
                  "components": {"azure.renderable": {"data": {"visible": True}}},
                  "materialSlots": {"unity-slot-0": "orig"}}
        nodes = [source, {"id": "other"}]
        skins = {"node": "m", "materials": ["first", "second"], "initial": 1}
        for _ in range(2):
            ids = apply_skins(nodes, skins)
            self.assertEqual(len(nodes), 3)
            self.assertEqual(len(ids), 2)
            by_id = {n["id"]: n for n in nodes}
            self.assertEqual([by_id[n]["components"]["azure.renderable"]["data"]["visible"] for n in ids],
                             [True, False])
            self.assertEqual([by_id[n]["materialSlots"]["unity-slot-0"] for n in ids], ["first", "second"])
            self.assertEqual({by_id[n]["resourceId"] for n in ids}, {"cup"})
            self.assertEqual({by_id[n]["parentId"] for n in ids}, {"t"})


if __name__ == "__main__":
    unittest.main()
