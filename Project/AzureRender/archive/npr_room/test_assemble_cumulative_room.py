import tempfile
import unittest
from pathlib import Path

from tools.npr_room.assemble_cumulative_room import install_light_groups, read_locked
from tools.npr_room.reference_inventory import digest


class CumulativeRoomTests(unittest.TestCase):
    def test_manifest_requires_source_identity_and_containment(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            asset = root / "source.txt"
            asset.write_text("source", encoding="utf-8")
            def entry(name, checksum):
                return {"root": "fixture", "path": name, "sha256": checksum}
            self.assertEqual(read_locked({"fixture": root}, entry("source.txt", digest(asset))), asset)
            with self.assertRaises(ValueError):
                read_locked({"fixture": root}, entry("source.txt", "0" * 64))
            with self.assertRaises(ValueError):
                read_locked({"fixture": root}, entry("../source.txt", digest(asset)))

    def test_second_fixture_keeps_other_scene_entities_and_switches_light_groups(self):
        level = {"nodes": [{"id": "actor", "components": {}}], "lights": []}
        def group(identity):
            return {"nodes": [{"id": identity, "components": {}}],
                    "lights": [{"id": identity, "nodeId": identity, "enabled": True}]}
        groups = install_light_groups(level, {"Dusk": group("desk"), "Storm": group("ceiling")}, "Dusk")
        self.assertEqual(groups, {"Dusk": ["room-phase-dusk-desk"], "Storm": ["room-phase-storm-ceiling"]})
        self.assertEqual(level["nodes"][0]["id"], "actor")
        self.assertTrue(level["lights"][0]["enabled"])
        self.assertFalse(level["lights"][1]["enabled"])
        controls = [row["components"]["azure.light-control"]["data"]["enabled"] for row in level["nodes"][1:]]
        self.assertEqual(controls, [True, False])


if __name__ == "__main__":
    unittest.main()
