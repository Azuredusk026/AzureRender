"""Desktop graphics layout contracts and action boundaries."""

from copy import deepcopy
import unittest

from .room_graphics_options import ACTIONS, COMMIT, QUALITY_ACTIONS, SCALE_ID, markup
from .room_graphics_panel import CHOICE, desktop_panel, verify_layout
from .test_room_graphics_options import inspect_preview


class DesktopGraphicsPanelTests(unittest.TestCase):
    def setUp(self):
        self.project = {"startupScene": "assets:/boot.azurelevel", "runtime": {
            "input": {name: [] for name in (*ACTIONS, "display-toggle", "settings-resolution-menu")}}}
        self.page = '''<head></head>
<button id="settings-mode-windowed" data-action="settings-mode-windowed"></button>
<button id="settings-mode-full" data-action="settings-mode-full"></button>
<div id="display-resolution-row">
<div class="settings-row"><span class="settings-row-label" id="display-resolution-label"></span><button id="display-resolution" data-action="settings-resolution-menu"></button></div>
<div id="settings-resolution-menu" style="display: none;">
</div>
</div>
''' + markup() + '''<div><span class="settings-row-label" id="display-frame-active-label"></span><input id="display-frame-active" data-action-on-blur="display-frame-active"/></div>
<div><span class="settings-row-label" id="display-frame-inactive-label"></span><input id="display-frame-inactive" data-action-on-blur="display-frame-inactive"/></div>
'''
        self.controller = '''local function showResolutionMenu(visible)
end
local function showSettingsTab(graphics)
end
local function publishSavedScale()
end
local function showOptions(reset)
    if reset then
        preview = percent
    end
end
local function editOptions()
    for index, name in ipairs(qualityNames) do
        if self:pressed("settings-quality-" .. name) then
            selected, commit = index - 1, true
        end
    end
end
function init()
    open, displayed, saved = false, nil, nil
    quality, percent, optionsLocale = 1, 100, nil
end'''

    def test_dropdown_preserves_actions_and_slider(self):
        original = deepcopy(self.project)
        project, page, controller = desktop_panel(self.project, self.page, self.controller)
        self.assertEqual(self.project, original)
        actions = project["runtime"]["input"]
        self.assertEqual(actions, {**original["runtime"]["input"], CHOICE: []})
        self.assertEqual(inspect_preview(page, actions),
                         {**inspect_preview(self.page, original["runtime"]["input"]), CHOICE: CHOICE})
        self.assertEqual(inspect_preview(page, actions)[SCALE_ID], COMMIT)
        self.assertEqual(page.count(f'data-action-on-release="{COMMIT}"'), 1)
        self.assertIn('id="settings-quality-menu" style="display: none;"', page)
        order = [page.index(f'id="{action}"') for action in QUALITY_ACTIONS]
        self.assertGreater(order[0], order[1])
        self.assertGreater(order[1], order[2])
        self.assertLess(page.index('id="settings-mode-full"'), page.index('id="settings-mode-windowed"'))
        self.assertLess(page.index('id="display-frame-inactive"'), page.index('id="display-frame-active"'))
        for menu in ("quality", "resolution"):
            self.assertEqual(page.count(f'id="settings-{menu}-arrow"'), 1)
        self.assertIn('self:ui_text("settings-quality-choice", labels[qualityNames[quality + 1]][locale])', controller)
        self.assertIn("showQualityMenu(not qualityMenu)", controller)
        self.assertEqual(controller.count("local function publishSavedScale()"), 1)
        self.assertNotIn("try_write_save", controller)
        with self.assertRaises(ValueError):
            desktop_panel(project, page, controller)

    def test_require_dedicated_interactive_actions(self):
        for name in (*ACTIONS, CHOICE):
            project = deepcopy(self.project)
            project["runtime"]["input"][name] = [290]
            with self.subTest(key=name), self.assertRaises(ValueError):
                desktop_panel(project, self.page, self.controller)
        for project in (dict(self.project, startupScene="assets:/room.azurelevel"), {}, {"runtime": None}):
            with self.assertRaises(ValueError):
                desktop_panel(project, self.page, self.controller)

    def test_reject_unrecognized_layout_and_controller(self):
        for page in (self.page + self.page, self.page.replace('type="range"', 'type="text"'),
                     self.page.replace('id="settings-mode-windowed"', 'id="obsolete"'),
                     self.page.replace('id="display-resolution-label"', 'id="obsolete"'),
                     self.page.replace('id="display-frame-inactive"', 'id="obsolete"')):
            with self.assertRaises(ValueError):
                desktop_panel(self.project, page, self.controller)
        for marker in ("local function showResolutionMenu", "local function showSettingsTab",
                       "local function publishSavedScale", "local function editOptions", "quality, percent"):
            with self.subTest(marker=marker), self.assertRaises(ValueError):
                desktop_panel(self.project, self.page, self.controller.replace(marker, "unknown"))

    def test_receipt_matches_gameplay_and_markup(self):
        panel = desktop_panel(self.project, self.page, self.controller)
        original = (self.project, self.page, self.controller)
        verify_layout(True, *panel)
        verify_layout(False, *original)
        for flag in (None, 1, 0, "0", "true", {}, []):
            with self.subTest(flag=flag), self.assertRaises(ValueError):
                verify_layout(flag, *panel)
        for i in range(3):
            for flag, normal, changed in ((False, original, panel), (True, panel, original)):
                mixed = list(normal)
                mixed[i] = changed[i]
                with self.subTest(index=i, enabled=flag), self.assertRaises(ValueError):
                    verify_layout(flag, *mixed)

    def test_metering_and_interactive_layout_are_exclusive(self):
        from .room_graphics_live import materialize
        for flag in (True, None, 1, "1"):
            with self.assertRaisesRegex(ValueError, "Desktop layout"):
                materialize(None, {}, {}, None, "isolated", desktop_layout=flag)
        with self.assertRaisesRegex(ValueError, "Cannot mix"):
            materialize(None, {}, {}, None, "isolated", matrix=True, interactive_tier=1, desktop_layout=True)
