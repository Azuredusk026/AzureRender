import base64
import json
import sys
import unittest
from pathlib import Path
from tempfile import TemporaryDirectory
from types import SimpleNamespace as Struct
from unittest.mock import patch

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[3]/"tools"/"importers"/"unity"))

from unity_equipment import EquipmentRig, reset_levels
from unity_equipment_assets import SurfaceLibrary, material_key, read
from unity_equipment_layers import compile_switches
from unity_equipment_source import collect, records


class EquipmentLayerTests(unittest.TestCase):
    def fixture(self, count=6):
        graph = {"schemaVersion": 7, "parameters": [], "graphLayers": [{"id": "a"+str(i)} for i in range(count)]}
        model = {"nodes": [{"name": "rig", "children": [1, 2, 3, 4]}]+[{} for _ in range(4)],
                 "animations": [], "buffers": [], "bufferViews": [], "accessors": []}
        return model, graph

    def test_hidden_container_only_yields_to_exclusive_equipment_surfaces(self):
        for native in (False, True):
            for protection in ("none", "sibling", "animated", "mesh", "partial"):
                with self.subTest(native=native, protection=protection):
                    model, graph = self.fixture()
                    root, group, one, two, other = model["nodes"]
                    root["children"] = [1]
                    group["children"] = [2, 3, 4]
                    one["mesh"], two["mesh"] = 0, 1
                    opacity = dict(schemaVersion=1, opacity=.25 if protection == "partial" else 0)
                    group["extensions"] = {"AZURE_node_opacity": opacity, "other": {"keep": True}}
                    if protection == "sibling":
                        other["mesh"] = 2
                    if protection == "mesh":
                        group["mesh"] = 2
                    if protection == "animated":
                        track = dict(channels=[dict(node=1, sampler=0)])
                        model["animations"].append(dict(extensions={"AZURE_node_opacity": track}))
                    compile_switches(model, graph, [dict(slot=1, initial=0, choices=[[], [2, 3]])],
                                     visibility_sets=native)
                    self.assertEqual("AZURE_node_opacity" in group["extensions"], protection != "none")
                    self.assertTrue(group["extensions"]["other"]["keep"])
                    for item in (one, two):
                        self.assertEqual(item["extensions"]["AZURE_node_opacity"]["opacity"], 0)

    def test_independent_slots_share_one_normalized_step_track(self):
        model, graph = self.fixture()
        layers = compile_switches(model, graph, [
            {"slot": 8, "initial": 1, "choices": [[1, 2], [3]]},
            {"slot": 2, "initial": 0, "choices": [[], [4]]}])
        self.assertEqual(len(layers), 1)
        self.assertEqual(len(graph["graphLayers"]), 7)
        state = graph["graphLayers"][-1]["graph"]["states"][0]
        self.assertEqual(state["timeParameter"], layers[0]["parameter"])
        self.assertFalse(state["loop"])
        self.assertEqual(state["duration"], 1)
        self.assertEqual(layers[0]["axes"], [8, 2])
        self.assertEqual(graph["parameters"][0]["default"], .625)
        clip = model["animations"][0]
        raw = base64.b64decode(model["buffers"][-1]["uri"].split(",", 1)[1])

        def values(index):
            acc = model["accessors"][index]
            view = model["bufferViews"][acc["bufferView"]]
            return list(np.frombuffer(raw, "<f4", acc["count"], offset=view["byteOffset"]))

        channels = clip["extensions"]["AZURE_node_opacity"]["channels"]
        for row in channels:
            target = row["node"]
            sampler = clip["samplers"][row["sampler"]]
            self.assertEqual(sampler["interpolation"], "STEP")
            self.assertEqual(values(sampler["input"]), [0, .25, .5, .75, 1])
            self.assertEqual(values(sampler["output"]), {
                1: [1, 1, 0, 0, 0], 2: [1, 1, 0, 0, 0], 3: [0, 0, 1, 1, 1], 4: [0, 1, 0, 1, 1]}[target])
            self.assertEqual(model["nodes"][target]["extensions"]["AZURE_node_opacity"]["opacity"], int(target == 3))

    def test_authored_shape_and_costume_share_the_same_cell(self):
        model, graph = self.fixture()
        model["nodes"][4].update(mesh=0, weights=[.25, 0.])
        model["meshes"] = [{"weights": [0., 0.]}]
        layers = compile_switches(model, graph, [
            {"slot": 1, "initial": 1, "choices": [[], [1]]},
            {"slot": 2, "initial": 0, "choices": [[], [2, 3]],
             "shape": {"node": 4, "target": 1, "values": [0., 1.]}}])
        self.assertEqual(layers[0]["sizes"], [2, 2])
        self.assertEqual(graph["graphLayers"][-1]["morphChannels"], [{"clip": 0, "node": 4, "targets": [1]}])
        clip = model["animations"][0]
        channel, = [c for c in clip["channels"] if c["target"]["path"] == "weights"]
        sampler = clip["samplers"][channel["sampler"]]
        self.assertEqual(channel["target"]["node"], 4)
        raw = base64.b64decode(model["buffers"][-1]["uri"].split(",", 1)[1])
        acc = model["accessors"][sampler["output"]]
        view = model["bufferViews"][acc["bufferView"]]
        values = np.frombuffer(raw, "<f4", acc["count"], offset=view["byteOffset"])
        np.testing.assert_array_equal(values.reshape(-1, 2), [[.25, v] for v in (0, 1, 0, 1, 1)])

    def test_duplicate_morph_driver_and_invalid_weights_fail_before_assembly(self):
        for values in ([0], [0, float("nan")], [0, 2], [0, 1]):
            model, graph = self.fixture()
            model["nodes"][4].update(mesh=0, weights=[0.])
            axis = {"slot": 2, "initial": 0, "choices": [[], [1]],
                    "shape": {"node": 4, "target": 0, "values": values}}
            items = [axis]
            if values == [0, 1]:
                items.append(dict(axis, slot=3, choices=[[], [2]]))
            with self.assertRaisesRegex(ValueError, "morph"):
                compile_switches(model, graph, items, visibility_sets=True)
            self.assertFalse(model["animations"])

    def test_grouping_is_bounded_and_rejects_cross_slot_conflicts(self):
        axes = [{"slot": i, "initial": 0, "choices": [[], [i]]} for i in (1, 2)]
        with self.assertRaisesRegex(ValueError, "layer"):
            compile_switches(*self.fixture(7), axes)
        axes[1]["choices"][0] = [1]
        with self.assertRaisesRegex(ValueError, "multiple"):
            compile_switches(*self.fixture(), axes)

    def test_native_sets_keep_four_authored_layers_and_one_visibility_layer(self):
        model, graph = self.fixture(4)
        axes = [{"slot": 1, "initial": 0, "choices": [[], [1, 2], [2]]},
                {"slot": 8, "initial": 1, "choices": [[], [3]]},
                {"slot": 2, "initial": 2, "choices": [[]] * 2 + [[4]] * 30}]
        # 192 combinations would overflow a stepped clip. The native table has 37 entries.
        controls = compile_switches(model, graph, iter(axes), visibility_sets=True)
        self.assertEqual([c["axes"] for c in controls], [[1], [8], [2]])
        self.assertEqual([c["sizes"] for c in controls], [[3], [2], [32]])
        self.assertEqual(len(graph["graphLayers"]), 5)
        layer = graph["graphLayers"][-1]
        self.assertEqual(len(model["animations"]), 1)
        self.assertNotIn("extensions", model["animations"][0])
        self.assertEqual(len(model["animations"][0]["channels"]), 1)
        self.assertEqual(model["animations"][0]["channels"][0]["target"]["path"], "scale")
        self.assertNotIn("timeParameter", layer["graph"]["states"][0])
        self.assertIn("AZURE_node_opacity", model["extensionsUsed"])
        for source, selector, dest, parameter in zip(axes, layer["visibilitySets"], controls, graph["parameters"]):
            self.assertEqual(selector["choices"], source["choices"])
            self.assertEqual(selector["encoding"], "normalized")
            self.assertEqual(selector["parameter"], dest["parameter"])
            self.assertEqual(dest["parameter"], parameter["name"])
            self.assertEqual(parameter["type"], "float")
            self.assertEqual(parameter["default"], (source["initial"] + .5) / len(source["choices"]))
        self.assertEqual([n["extensions"]["AZURE_node_opacity"]["opacity"] for n in model["nodes"][1:5]],
                         [0, 0, 1, 1])

    def test_invalid_native_axis_rolls_back_before_writing_any_nodes(self):
        for count, flag, second in [
                (7, True, [[], [3]]), (4, 1, [[], [2]]), (4, True, [[], [1]]),
                (4, True, [[2]]), (4, True, [[], [2]] + [[]] * 31), (4, True, [[], [7]])]:
            model, graph = self.fixture(count)
            original = json.dumps([model, graph])
            with self.assertRaises(ValueError):
                compile_switches(model, graph, [{"slot": 1, "initial": 1, "choices": [[], [1]]},
                                                {"slot": 2, "initial": 0, "choices": second}],
                                 visibility_sets=flag)
            self.assertEqual(json.dumps([model, graph]), original)

    def test_reused_surface_between_choices_and_no_draw_option(self):
        model, graph = self.fixture()
        layers = compile_switches(model, graph, [{"slot": 3, "initial": 2, "choices": [[1, 2], [2, 3], []]}])
        self.assertEqual(layers[0]["sizes"], [3])
        self.assertEqual(len(model["animations"][0]["extensions"]["AZURE_node_opacity"]["channels"]), 3)
        for n in model["nodes"][1:4]:
            self.assertEqual(n["extensions"]["AZURE_node_opacity"]["opacity"], 0)



def ref(key):
    return {"fileID": str(key)}


def table(*pairs):
    return {"m_list": [{"Key": str(k), "Value": v} for k, v in pairs]}


class EquipmentSources(unittest.TestCase):
    def setUp(self):
        self.r = {"5": {"transform": "5"}, "6": {"transform": "6"}}
        self.master = {"slots": [{"id": 11, "key": "Desk"}],
                       "models": [{"id": 91, "slot": 11, "key": "Desk1"}],
                       "skins": [{"id": 0, "slot": 11, "model": 91, "key": "Blue"},
                                 {"id": 5, "slot": 11, "model": 91, "key": "Red"}]}
        self.obj = {"_categoryType": "11", "_meshFilters": [ref(9)], "_meshRenderers": [ref(7)],
                    "_skinDatas": table((0, {"Mesh": ref(1)}), (5, {"Mesh": ref(2)}))}
        self.c = Struct(owners={"50": "5", "60": "6"}, children={},
                        docs={"7": Struct(kind="MeshRenderer", data={"m_GameObject": ref(50)}),
                              "9": Struct(kind="MeshFilter", data={"m_GameObject": ref(50)}),
                              "8": Struct(kind="MonoBehaviour", data=self.obj)})

    def test_zero_is_a_valid_skin_and_repeated_renderers_share_choices(self):
        self.c.docs["3"] = Struct(kind="MonoBehaviour", data={"_categoryType": 11, "_modelObjs":
                                 table((91, [ref(60)])), "_skinObjs": table()})
        jobs = collect(self.c, self.master, self.r)
        self.assertEqual({j["kind"] for j in jobs}, {"common", "active"})
        job = next(j for j in jobs if j["kind"] == "common")
        self.assertEqual(job["parts"][0][0]["mesh"], ref(1))
        self.assertEqual(job["parts"][5][0]["transform"], "5")
        self.assertEqual([j for j in jobs if j["kind"] == "active"][0]["parts"][0][0]["transform"], "6")

    def test_dangling_skin_slot_duplicate_index_and_mismatched_filter_fail(self):
        with self.assertRaisesRegex(ValueError, "Duplicate"):
            records({"k": table((1, False), ("1", True))}, "k")
        self.obj["_categoryType"] = "4"
        with self.assertRaisesRegex(ValueError, "slot"):
            collect(self.c, self.master, self.r)
        self.obj["_categoryType"] = "11"
        self.c.docs["7"].data["m_GameObject"] = ref(60)
        with self.assertRaisesRegex(ValueError, "renderer"):
            collect(self.c, self.master, self.r)
        self.c.docs["7"].data["m_GameObject"] = ref(50)
        self.obj["_skinDatas"]["m_list"].pop()
        with self.assertRaisesRegex(ValueError, "skin"):
            collect(self.c, self.master, self.r)

    def test_separate_lens_frame_and_explicit_none(self):
        self.master["models"].append({"id": 93, "key": "Desk_None", "slot": 11})
        self.master["skins"][1]["model"] = 93
        self.c.docs["6"] = Struct(kind="MeshFilter", data={"m_GameObject": ref(60)})
        self.obj.clear()
        self.obj.update(_frameMeshFilter=ref(9), _frameMeshRenderer=ref(7), _lensMeshFilter=ref(6),
                        _skinDatas=table((0, {"Mesh": ref(1), "LensMesh": ref(2)})))
        job, = collect(self.c, self.master, self.r)
        self.assertEqual(job["parts"][5], [])
        self.assertEqual(job["parts"][0][1]["mesh"], ref(2))
        self.assertIsNone(job["parts"][0][1]["material"])



class EquipmentSurfaces(unittest.TestCase):
    def test_two_main_emission_pairs_share_geometry_but_not_materials(self):
        with TemporaryDirectory() as root:
            project = Struct(resolve=lambda ref: Path(root) / (ref["guid"] + ".png"))
            compiler = Struct(output=Path(root), project=project)
            mat = {"guid": "a"*32, "fileID": "1"}
            template = {"surface": {"materials": [{"pbrMetallicRoughness": {"baseColorTexture": {"index": 0}},
                                                    "emissiveFactor": [.4, .3, .2]}],
                                    "textures": [{"source": 0}]},
                        "textures": {"0": {"asset": "base", "usage": "linear"}}}
            path = compiler.output / ("material-" + material_key(mat) + ".azurematerial")
            path.write_text(json.dumps(template), encoding="utf-8")
            lib = SurfaceLibrary(compiler)
            values = {"Material": mat, "MainTex": {"guid": "0"*32, "fileID": "4"}}

            def texture(project, reference):
                return b"\x89PNG\r\n\x1a\n" + reference["guid"].encode()

            with patch("unity_equipment_assets.texture_source", side_effect=texture):
                first = lib.material(values)
                alt = dict(values, EmissionTex={"guid": "1"*32, "fileID": "2"})
                second = lib.material(alt)
                self.assertNotEqual(first, second)
                self.assertEqual(lib.material(alt), second)
                doc = read(compiler.output / ("material-" + second + ".azurematerial"))
                self.assertEqual(doc["surface"]["materials"][0]["emissiveTexture"], {"index": 1})
                self.assertEqual(doc["surface"]["materials"][0]["emissiveFactor"], [.4, .3, .2])
                self.assertNotEqual(doc["textures"]["0"]["asset"], doc["textures"]["1"]["asset"])
            self.assertEqual(read(path), template)


class EquipmentAssembly(unittest.TestCase):
    @staticmethod
    def swap_mesh(cast=True):
        primitive = {"indices": 0, "attributes": {"POSITION": 1}, "material": 0}
        if not cast:
            primitive["extras"] = {"azureCastShadows": False}
        return {"meshes": [{"primitives": [primitive]}], "materials": [{"name": "Body"}],
                "buffers": [], "bufferViews": [], "accessors": []}

    def test_replacement_mesh_inherits_casting_per_animated_renderer(self):
        model = self.swap_mesh(False)
        model["meshes"] += self.swap_mesh()["meshes"]
        model["nodes"] = [{"name": "Leaf", "mesh": i} for i in range(2)]
        rig = EquipmentRig({"model": model, "slots": {}}, Struct(model=lambda _: self.swap_mesh()))
        same = {"guid": "b" * 32, "fileID": 6}
        a, b = (rig.place(i, same, "metal") for i in range(2))
        def casts(node):
            item = model["meshes"][model["nodes"][node]["mesh"]]["primitives"][0]
            return item.get("extras", {}).get("azureCastShadows", True)
        self.assertFalse(casts(a))
        self.assertTrue(casts(b))

    def test_static_swap_preserves_casting_without_mutating_the_same_source_mesh(self):
        with TemporaryDirectory() as folder:
            root = Path(folder)
            lib = SurfaceLibrary(Struct(output=root))
            base = self.swap_mesh()
            lib.model = lambda _: base
            same = {"guid": "c" * 32, "fileID": 5}
            (root / "first.gltf").write_text(json.dumps(self.swap_mesh(False)))
            (root / "second.gltf").write_text(json.dumps(base))
            first = lib.publish_static(same, "first.gltf")
            second = lib.publish_static(same, "second.gltf")
            self.assertNotEqual(first["id"], second["id"])
            self.assertEqual(read(root / second["asset"][8:]), base)
            self.assertEqual(read(root / first["asset"][8:]), self.swap_mesh(False))
            self.assertEqual(base, self.swap_mesh())

    def test_same_joint_keeps_pose_and_shares_original_skin_and_accessors(self):
        graph = {"parameters": []}
        mesh = {"nodes": [{"name": "Root", "children": [1]},
                          {"name": "Boot", "mesh": 0, "translation": [1, 2, 3], "skin": 4}],
                "materials": [{"name": "Base"}],
                "meshes": [{"primitives": [{"attributes": {"JOINTS_0": 12}, "material": 0}]}],
                "animations": [{"channels": [{"target": {"node": 1, "path": "translation"}}]}]}
        patch = {"model": mesh, "graph": graph, "slots": {}}
        group = EquipmentRig(patch, None)
        first = group.place(1, None, "blue")
        second = group.place(1, None, "red")
        self.assertEqual(first, group.place(1, None, "blue"))
        self.assertNotEqual(first, second)
        self.assertNotIn("mesh", mesh["nodes"][1])
        self.assertEqual(mesh["nodes"][1]["translation"], [1, 2, 3])
        self.assertEqual(mesh["nodes"][1]["children"], [first, second])
        for joint in [first, second]:
            data = mesh["nodes"][joint]
            self.assertEqual(data["skin"], 4)
            self.assertEqual(mesh["meshes"][data["mesh"]]["primitives"][0]["attributes"]["JOINTS_0"], 12)
        self.assertEqual(patch["slots"], {"unity-slot-1": "blue", "unity-slot-2": "red"})

    def test_refresh_removes_only_previous_owned_instances_and_restores_visibility(self):
        root = {"id": "r", "components": {"azure.renderable": {"data": {"visible": False}}}}
        level = {"nodes": [root, {"id": "unrelated"}, {"id": "s", "unityEquipmentSource": "r"}],
                 "resources": [{"id": "a"}, {"id": "b"}],
                 "unityEquipment": {"visibility": {"r": True}, "resources": ["b"]}}
        reset_levels([level])
        reset_levels([level])
        self.assertEqual([n["id"] for n in level["nodes"]], ["r", "unrelated"])
        self.assertTrue(root["components"]["azure.renderable"]["data"]["visible"])
        self.assertEqual(level["resources"], [{"id": "a"}])
