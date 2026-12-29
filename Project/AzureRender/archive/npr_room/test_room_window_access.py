"""Check the window selector viewport against source-ordered controls."""

import re
import unittest

from tools.npr_room.room_window_access import CLOSE, install_navigation, install_viewport, stack_window_rows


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
        self.assertIn("#room-window-options-list button {\n    z-index: 1;", result)

    def test_layering_upgrades_the_existing_scroll_view_without_changing_clipping(self):
        markup = ("#room-window-options-list { overflow-y: auto; }\n"
                  "#room-window-options-list button { width: 92%; }\n"
                  "#room-window-options-close { z-index: 8; }")
        result = stack_window_rows(markup)
        self.assertIn("#room-window-options-list button {\n    z-index: 1;", result)
        self.assertEqual(result.replace("\n    z-index: 1;", ""), markup)
        self.assertEqual(stack_window_rows(result), result)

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
