"""Verify release and diagnostic room interface assembly."""

import unittest

from tools.npr_room.room_atlas_compatibility import compile_atlas, switch_controller
from tools.npr_room.room_player_entries import BOOK_ACTIONS, install_books, remove_atlas_diagnostics


class RoomPlayerEntriesTests(unittest.TestCase):
    def test_release_drops_the_compiled_atlas_and_preserves_the_actual_button(self):
        document = ('<style></style><div id="opening-room-facilities">'
                    '<button id="memo" data-action="notes-toggle">Notes</button></div>')
        program = "local roomWorkstation\n    local languageChanged = roomLanguage and roomLanguage:update()"
        entry = {"textureRectangle": {"x": 1, "y": 1, "width": 10, "height": 10},
                 "logicalRectangle": {"width": 10, "height": 10}, "textureOffset": {"x": 0, "y": 0}}
        diagnostic, _ = compile_atlas(document, "room-compatibility-atlas.png", (16, 16), {
            "memo": dict.fromkeys(("normal", "hover", "live"), entry),
        })
        debug_script = switch_controller(program)
        actions = {"notes-toggle": [], "atlas-compat-toggle": []}
        rml, script = remove_atlas_diagnostics(diagnostic, debug_script, actions)
        self.assertIn('<button id="memo" data-action="notes-toggle">Notes</button>', rml)
        self.assertIn('id="atlas-compat-switch"', diagnostic)
        self.assertNotIn("atlas-compat", rml)
        self.assertEqual(script, program)
        self.assertEqual(actions, {"notes-toggle": []})

    def test_bookshelf_picker_reuses_the_chapter_controller_and_its_gate(self):
        document = '<style></style><div id="opening-room-facilities"></div>'
        program = '''local function new_room_opening(roomLanguage, level, setMotion)
    return new_story_room(self, new_story_book_layout(self, story_book_layouts, "Book_1", "later_01", 1))
end
        if selfTalk then selfTalk:interrupted() end
        return
    end
    if roomToolbar then
    local voicedWork = 0'''
        actions = {"room-voice-talk": [66]}
        rml, script = install_books(document, program, actions)
        self.assertEqual(script.count('new_story_book_layout(self, story_book_layouts, "Book_1", "later_01", 1)'), 1)
        self.assertIn("new_story_room(self, books)", script)
        self.assertIn("books:canChoose()", script)
        self.assertIn("roomBookMenu:close()", script)
        for control in BOOK_ACTIONS:
            self.assertIn(f'id="{control}" data-action="{control}"', rml)
            self.assertEqual(actions[control], [])
        self.assertEqual(actions["room-voice-talk"], [66])
