import tempfile
import unittest
from pathlib import Path

from tools.npr_room.penguin_delivery import merge_controller


class PenguinDeliveryTests(unittest.TestCase):
    def test_receive_layers_without_replacing_local_gameplay(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            base, local, issued = (root / key for key in ("base.lua", "room.lua", "issued.lua"))
            source = "local menu = 1\n" + ("-- gap\n" * 8) + "local layers = false\n"
            base.write_text(source)
            local.write_text(source.replace("menu = 1", "menu = 5"))
            issued.write_text(source.replace("false", "true"))
            merged = merge_controller(local, base, issued).decode().splitlines()
            self.assertEqual(merged[0], "local menu = 5")
            self.assertEqual(merged[-1], "local layers = true")
            local.write_text(source.replace("false", "nil"))
            with self.assertRaisesRegex(ValueError, "conflict"):
                merge_controller(local, base, issued)
