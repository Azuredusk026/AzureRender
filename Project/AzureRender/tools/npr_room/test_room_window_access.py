"""Check the window selector viewport against source-ordered controls."""

import re
import unittest

from tools.npr_room.room_window_access import CLOSE, install_navigation, install_viewport


class WindowMenuAccessTests(unittest.TestCase):
    def test_viewport_keeps_original_controls_and_moves_close_outside_scroll(self):
        original = (
            '<style></style><div id="room-window-options" style="display: none; overflow-y: auto;">'
            '<button id="room-select-window-reference-window-2" data-action="existing-first">First</button>\n'
            '<button id="room-select-window-reference-window-7" data-action="existing-second">Second</button>'
            '</div>'
        )
        result = install_viewport(original)
        actions = re.findall(r'data-action="([^"]+)"', result)
        self.assertEqual(actions, [CLOSE, "existing-first", "existing-second"])
        self.assertLess(result.index(f'id="{CLOSE}"'), result.index('id="room-window-options-list"'))
        self.assertIn("overflow-y: auto", result)
        self.assertIn("nav-down: tree-order", result)
        self.assertIn("#room-window-options-toggle { tab-index: auto;", result)

    def test_navigation_preserves_the_rules_and_selection_dispatch(self):
        original = '''local window_list_open = false
function update(dt)
    normal_ambient_update(dt)
    if self:pressed("room-window-options-toggle") then
        window_list_open = not window_list_open
        self:ui_visible("room-window-options", window_list_open)
    end
    if window_list_open then access:refresh() end
    scenery_catalog:select(id)
end'''
        result = install_navigation(original)
        self.assertIn('self:ui_reset_scroll("room-window-options-list")', result)
        self.assertIn('self:ui_focus("room-window-options-close")', result)
        self.assertIn('self:ui_focus("room-window-options-toggle")', result)
        self.assertIn("if window_list_open then access:refresh() end", result)
        self.assertIn("scenery_catalog:select(id)", result)
