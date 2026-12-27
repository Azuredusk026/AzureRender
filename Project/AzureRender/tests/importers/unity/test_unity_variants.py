import unittest
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools/importers/unity"))

from unity_source import Object
from unity_variants import apply, discover, manifest, decoration_manifest, discover_decoration_slots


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


if __name__ == "__main__":
    unittest.main()
