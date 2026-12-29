"""Check theme composition against both room assembly forms."""

import re
import unittest

from tools.npr_room.room_workstation import apply_theme


class RoomThemeTests(unittest.TestCase):
    def test_theme_preserves_actions_and_passes_through_timer_captions(self):
        glyph = '<span class="music-mode-glyph" aria-hidden="true"></span>'
        for attributes in ("", ' class="atlas-compat-control"'):
            with self.subTest(attributes=attributes):
                document = (
                    '<style></style>'
                    f'<div id="room-timer-dial"{attributes}>'
                    '<button id="timer-toggle-button" data-action="timer-toggle"></button></div>'
                    f'<button id="music-repeat" data-action="music-repeat">{glyph}</button>'
                    f'<button id="music-shuffle" data-action="music-shuffle">{glyph}</button>'
                )
                result = apply_theme(document)
                actions = r'<button id="([^"]+)" data-action="([^"]+)"'
                self.assertEqual(re.findall(actions, document), re.findall(actions, result))
                self.assertEqual(result.count('class="room-timer-inset"'), 1)
                self.assertEqual(result.count('class="room-mode-arrow"'), 2)
                caption = re.search(r'#timer-voice-caption\s*\{([^}]+)\}', result).group(1)
                self.assertIn("pointer-events: none", caption)
