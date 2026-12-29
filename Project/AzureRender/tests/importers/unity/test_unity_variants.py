import unittest
import json
import tempfile
from unittest.mock import patch
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

from unity_source import Object
from unity_variants import (apply, apply_decoration_defaults, apply_decoration_state,
                            apply_decoration_gltf_visibility, discover, manifest,
                            decoration_manifest, discover_decoration_slots)


class UnityVariantTests(unittest.TestCase):
    def setUp(self):
        self.objects = {}
        self.transforms = {}
        self.children = {"0": ["parent"]}
        self.active = {"parent": True}
        self._add("parent", "DateTime", "0", True)
        for index, (name, enabled) in enumerate((("day", False), ("sunset", False),
                                                 ("night", True), ("cloudy", False))):
            root = f"{name}-root"
            leaf = f"{name}-mesh"
            self._add(root, name, "parent", enabled)
            self._add(leaf, "SkyMesh", root, True)
            self.children.setdefault(root, []).append(leaf)
            self.children.setdefault("parent", []).append(root)

    def _add(self, key, name, father, active):
        game_object = str(len(self.objects) + 1)
        self.objects[game_object] = Object("GameObject", {"m_Name": name,
            "m_IsActive": "1" if active else "0"}, None, game_object)
        self.transforms[key] = Object("Transform", {"m_GameObject": {"fileID": game_object},
            "m_Father": {"fileID": father}}, None, key)
        self.active[key] = active

    def test_discovery_requires_one_authored_default_and_exports_slots(self):
        docs = dict(self.objects)
        docs.update(self.transforms)
        # Add a renderer to every semantic root so the detector stays structural.
        for key in ("day-root", "sunset-root", "night-root", "cloudy-root"):
            owner = self.transforms[key].data["m_GameObject"]["fileID"]
            docs[f"renderer-{key}"] = Object("MeshRenderer", {"m_GameObject": {"fileID": owner},
                "m_Enabled": "1"}, None, f"renderer-{key}")
        rows = discover(docs, self.transforms, self.objects, self.children, self.active)
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["default"], "night")
        self.assertEqual(set(rows[0]["variants"]), {"day", "sunset", "night", "cloudy"})
        self.assertEqual(manifest(rows)[0]["variants"]["day"]["descendantCount"], 1)

    def test_apply_toggles_renderable_descendants_by_scenario(self):
        docs = dict(self.objects)
        docs.update(self.transforms)
        for key in ("day-root", "sunset-root", "night-root", "cloudy-root"):
            owner = self.transforms[key].data["m_GameObject"]["fileID"]
            docs[f"renderer-{key}"] = Object("MeshRenderer", {"m_GameObject": {"fileID": owner},
                "m_Enabled": "1"}, None, f"renderer-{key}")
        rows = discover(docs, self.transforms, self.objects, self.children, self.active)
        level = {"nodes": [{"id": f"mesh-{key}", "components": {"azure.renderable":
            {"data": {"visible": True}}}} for key in ("day-root", "sunset-root", "night-root", "cloudy-root")]}
        apply(level, rows, "day")
        visible = {n["id"]: n["components"]["azure.renderable"]["data"]["visible"] for n in level["nodes"]}
        self.assertTrue(visible["mesh-day-root"])
        self.assertFalse(visible["mesh-night-root"])

    def test_decoration_slot_requires_one_active_renderable_sibling(self):
        self.children["parent"] = ["headphone-a", "headphone-b"]
        self._add("headphone-a", "m_Headphone", "parent", True)
        self._add("headphone-b", "m_Headphone_cat", "parent", False)
        docs = dict(self.objects)
        docs.update(self.transforms)
        for key in ("headphone-a", "headphone-b"):
            owner = self.transforms[key].data["m_GameObject"]["fileID"]
            docs[f"renderer-{key}"] = Object("MeshRenderer", {"m_GameObject": {"fileID": owner},
                "m_Enabled": "1"}, None, f"renderer-{key}")
        slots = discover_decoration_slots(docs, self.transforms, self.objects,
                                          self.children, self.active)
        headphone = [row for row in slots if row["slot"] == "headphone"]
        self.assertEqual(len(headphone), 1)
        self.assertEqual(decoration_manifest(headphone)[0]["default"], "headphone-a")

    def test_declarative_defaults_select_variant_or_empty_slot(self):
        self.children["parent"] = ["headphone-a", "headphone-b", "hat-a", "hat-b"]
        self._add("headphone-a", "m_Headphone", "parent", True)
        self._add("headphone-b", "m_Headphone_cat", "parent", False)
        self._add("hat-a", "m_beret", "parent", True)
        self._add("hat-b", "m_christmashat", "parent", False)
        docs = dict(self.objects)
        docs.update(self.transforms)
        for key in ("headphone-a", "headphone-b", "hat-a", "hat-b"):
            owner = self.transforms[key].data["m_GameObject"]["fileID"]
            docs[f"renderer-{key}"] = Object("MeshRenderer", {"m_GameObject": {"fileID": owner},
                "m_Enabled": "1"}, None, f"renderer-{key}")
        slots = discover_decoration_slots(docs, self.transforms, self.objects,
                                          self.children, self.active)
        apply_decoration_defaults(slots, {"decorationDefaults": [
            {"slot": "headphone", "nameContains": ["cat"]},
            {"slot": "headwear", "selection": None},
        ]})
        level = {"nodes": [{"id": "mesh-" + key, "components": {"azure.renderable":
            {"data": {"visible": True}}}} for key in ("headphone-a", "headphone-b", "hat-a", "hat-b")]}
        apply_decoration_state(level, slots)
        self.assertIsNone(next(row for row in slots if row["slot"] == "headwear")["default"])
        visible = {n["id"]: n["components"]["azure.renderable"]["data"]["visible"] for n in level["nodes"]}
        self.assertTrue(visible["mesh-headphone-b"])
        self.assertFalse(visible["mesh-headphone-a"])
        self.assertFalse(visible["mesh-hat-a"])

    def test_declarative_ancestor_filter_hides_duplicate_gltf_instance(self):
        slots = [{"slot": "cup", "parent": "stuff", "default": "cup-root",
                  "variants": [{"root": "cup-root", "name": "m_cup", "active": True,
                                "descendants": []},
                               {"root": "plate-root", "name": "m_cup_plate", "active": False,
                                "descendants": []}]}]
        apply_decoration_defaults(slots, {"decorationDefaults": [
            {"slot": "cup", "nameContains": ["cup"], "nameExcludes": ["plate"],
             "hideAncestorNameContains": ["Character_RightHandIndex2", "m_coffeemaker"]},
        ]})
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "mesh-7902.gltf"
            nodes = [{} for _ in range(325)]
            nodes[324] = {"name": "m_Cup"}
            path.write_text(json.dumps({"nodes": nodes}), encoding="utf-8")
            level_nodes = [
                {"id": "node-7222", "name": "Character_RightHandIndex2"},
                {"id": "node-7679", "name": "m_cup", "parentId": "node-7222"},
                {"id": "node-8361", "name": "m_Cup", "parentId": "node-7679"},
            ]
            bindings = [{"source": "Assets/Mesh/m_Cup.asset", "mesh": "mesh-7902.gltf",
                         "meshNode": 324, "transform": "8361"}]
            self.assertEqual(apply_decoration_gltf_visibility(folder, slots, bindings,
                                                               level_nodes), 1)
            result = json.loads(path.read_text(encoding="utf-8"))
            self.assertEqual(result["nodes"][324]["extensions"]["AZURE_node_opacity"]["opacity"], 0)
            static_path = Path(folder) / "mesh-7346.gltf"
            static_path.write_text(json.dumps({"nodes": [{"name": "m_Cup"}]}),
                                   encoding="utf-8")
            level_nodes.extend([
                {"id": "node-8019", "name": "m_coffeemaker"},
                {"id": "node-7346", "name": "m_Cup", "parentId": "node-8019"},
            ])
            bindings.append({"source": "Assets/Mesh/Combined Mesh (root_ scene) 5.asset",
                             "mesh": "mesh-7346.gltf", "transform": "7346"})
            self.assertEqual(apply_decoration_gltf_visibility(folder, slots, bindings,
                                                               level_nodes), 2)
            static = json.loads(static_path.read_text(encoding="utf-8"))
            self.assertEqual(static["nodes"][0]["extensions"]["AZURE_node_opacity"]["opacity"], 0)
            self.assertIn("AZURE_node_opacity", static["extensionsUsed"])

    def test_previous_rig_requires_generated_motion_and_geometry_on_the_same_binding(self):
        from unity_outfits import published_rigs
        def rig(resource, motion):
            return dict(resourceId=resource, components={"azure.animator": {"data": {"asset": "assets:/"+motion}}})
        level = dict(resources=[dict(id="a", asset="assets:/choices-a.gltf"),
                                dict(id="b", asset="assets:/choices-b.gltf"),
                                dict(id="c", asset="assets:/c.gltf")],
                     nodes=[rig("a", "choices-a.json"), rig("b", "b.json"), rig("c", "choices-c.json")])
        self.assertEqual(published_rigs([level, level]), {"choices-a.gltf"})

    def test_unselected_generated_rig_follows_the_source_after_a_platform_change(self):
        from unity_outfits import include_inactive_rigs
        with tempfile.TemporaryDirectory() as target:
            root = Path(target)
            model = {"materials": [{"extras": {"azureSlotId": "base", "unityLilToon": {"schemaVersion": 1}}}]}
            graph = {"initial": "pause", "states": [{"name": "pause"}]}
            (root / "seat.gltf").write_text(json.dumps(model))
            (root / "seat.json").write_text(json.dumps(graph))
            node = {"id": "chair", "resourceId": "part", "components": {
                "azure.animator": {"data": {"asset": "assets:/choices-seat.json", "state": "old"}},
                "azure.renderable": {"data": {"visible": False}}}}
            level = {"nodes": [node], "resources": [{"id": "part", "asset": "assets:/choices-seat.gltf"}]}
            bindings = [{"node": "chair", "mesh": "seat.gltf"}]
            previous = {"other": {"changed": True}}
            include_inactive_rigs(root, [level], bindings, previous)
            self.assertEqual(previous["chair"]["model"], model)
            self.assertEqual(previous["chair"]["graph"], graph)
            self.assertEqual(previous["chair"]["state"], "pause")
            self.assertEqual(previous["chair"]["slots"], {})
            self.assertEqual(previous["other"], {"changed": True})
            self.assertFalse(node["components"]["azure.renderable"]["data"]["visible"])
            current = {"chair": {"changed": True}}
            include_inactive_rigs(root, [level], bindings, current)
            self.assertEqual(current, {"chair": {"changed": True}})
            level["resources"][0]["asset"] = "assets:/unrelated.gltf"
            empty = {}
            include_inactive_rigs(root, [level], bindings, empty)
            self.assertEqual(empty, {})

    def test_bad_child_index_and_cyclic_parent_do_not_patch_a_model(self):
        slots = [{"default": "a", "hideAncestorNameContains": ["hidden"],
                  "variants": [{"root": "a", "name": "cup"}, {"root": "b", "name": "other"}]}]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "prop.gltf"
            path.write_text(json.dumps({"nodes": [{"name": "other", "children": [-1]}]}), encoding="utf8")
            with self.assertRaisesRegex(ValueError, "child"):
                apply_decoration_gltf_visibility(folder, slots)
            path.write_text(json.dumps({"nodes": [{"name": "cup"}]}), encoding="utf8")
            with self.assertRaisesRegex(ValueError, "Cyclic"):
                apply_decoration_gltf_visibility(folder, slots, [{"mesh": path.name, "transform": "1"}],
                                                 [{"id": "node-1", "name": "cup", "parentId": "node-1"}])
            self.assertNotIn("extensions", path.read_text("utf8"))

    def test_gltf_refresh_skips_generated_rig_and_preserves_identical_sources(self):
        slots = [{"default": "a", "variants": [{"root": "b", "name": "Hidden"}]}]
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            base, copy = root / "rig.gltf", root / "choices-rig.gltf"
            raw = json.dumps({"nodes": [{"name": "Hidden", "children": [1]}, {"name": "Held"}]})
            base.write_text(raw, encoding="utf8")
            copy.write_text(raw, encoding="utf8")
            # A generated skin owns its own opacity track, independent of the source.
            self.assertEqual(apply_decoration_gltf_visibility(root, slots, generated={copy.name}), 1)
            self.assertEqual(copy.read_text("utf8"), raw)
            for node in json.loads(base.read_bytes())["nodes"]:
                self.assertEqual(node["extensions"]["AZURE_node_opacity"]["opacity"], 0)
            with patch.object(Path, "write_text", side_effect=AssertionError("unchanged model rewritten")):
                self.assertEqual(apply_decoration_gltf_visibility(root, slots, generated={copy.name}), 1)
            # An explicit source binding takes precedence even for a colliding name.
            bound = [{"mesh": "assets:/" + copy.name}]
            self.assertEqual(apply_decoration_gltf_visibility(root, slots, bound, generated={copy.name}), 2)
            self.assertNotEqual(copy.read_text("utf8"), raw)

    def test_shared_gltf_submesh_binding_does_not_hide_character_resource(self):
        slots = [{"slot": "headphone", "parent": "character", "default": "cat",
                  "variants": [{"root": "cat", "name": "m_Headphone_cat", "active": True,
                                "descendants": []},
                               {"root": "full", "name": "m_Headphone", "active": False,
                                "descendants": []}]}]
        level = {"nodes": [{"id": "mesh-character", "components":
                             {"azure.renderable": {"data": {"visible": False}}}},
                            {"id": "mesh-cat", "components":
                             {"azure.renderable": {"data": {"visible": True}}}}]}
        bindings = [{"transform": "full", "node": "mesh-character", "meshNode": 3},
                    {"transform": "cat", "node": "mesh-cat"}]
        apply_decoration_state(level, slots, bindings)
        self.assertTrue(level["nodes"][0]["components"]["azure.renderable"]["data"]["visible"])
        self.assertTrue(level["nodes"][1]["components"]["azure.renderable"]["data"]["visible"])


if __name__ == "__main__":
    unittest.main()
