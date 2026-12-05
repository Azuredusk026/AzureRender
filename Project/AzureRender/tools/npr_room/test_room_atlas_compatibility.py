"""Check source geometry and opt-in witness attachment without private assets."""

import unittest

from tools.npr_room.room_atlas_compatibility import compile_atlas, sprite_geometry


ENTRY = {
    "textureRectangle": {"x": 11, "y": 20, "width": 10, "height": 8},
    "logicalRectangle": {"width": 20, "height": 20},
    "textureOffset": {"x": 3, "y": 7},
}


class AtlasCompatibility(unittest.TestCase):
    def test_atlas_origin_and_logical_padding(self):
        self.assertEqual(sprite_geometry((64, 64), ENTRY), ((11, 36, 10, 8), (15, 25, 50, 40)))
        with self.assertRaises(ValueError):
            sprite_geometry((20, 64), ENTRY)

    def test_witness_preserves_the_real_action_and_ignores_data_attributes(self):
        document = ('<rml><head><style></style></head><body><div id="opening-room-facilities">'
                    '<span data-id="notes"></span><button id="notes" class="tool" data-action="notes-toggle">'
                    'Notes</button></div></body></rml>')
        result, mapping = compile_atlas(document, "atlas.png", (64, 64), {
            "notes": dict.fromkeys(("normal", "hover", "live"), ENTRY),
        })
        self.assertIn('<span data-id="notes"></span>', result)
        self.assertIn('<button id="notes" class="tool atlas-compat-control" data-action="notes-toggle">', result)
        self.assertIn('>Notes</button>', result)
        self.assertIn('compatibility-0-normal: 11px 36px 10px 8px;', result)
        self.assertEqual(mapping[0]["control"], "notes")
