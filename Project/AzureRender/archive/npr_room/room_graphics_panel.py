"""Desktop Room panel for the isolated project. Keep the existing save and scene contracts."""

from copy import deepcopy
import re

from .room_graphics_options import ACTIONS, QUALITY_ACTIONS, markup
from .room_parity_audit import require
from .room_ui_project import replace_once

CHOICE = "settings-quality-choice"
STYLE = """
#display-panel {
    top: 0; width: 112vh; height: 81.5vh; max-height: 81.5vh;
    margin-left: -56vh; padding: 0; border-radius: 0;
    background-color: #040412df; color: #ffffff; font-size: 2.15vh;
}
#display-panel #settings-title {
    font-size: 3.2vh; line-height: 4vh; margin: 1.6vh 0 1.25vh 3.7vh;
}
#display-panel button, #display-panel input {
    padding: .26vh .65vh; border-radius: .58vh; border: .16vh #666484;
    background-color: #171629; font-size: 2vh; color: #ffffff;
}
#display-panel button { background-color: #2d2b46; border-color: transparent; }
#display-panel button:hover, #display-panel input:focus, #display-panel button:focus {
    background-color: #44405e; border-color: #bcb8dc;
}
#display-panel button.selected {
    border-left-color: #59d8ee; border-top-color: #84d3ec;
    border-right-color: #dc4b9b; border-bottom-color: #714879;
    background-color: #2c2b43;
}
#display-panel #settings-close {
    top: .95vh; right: .95vh; height: 2.6vh; width: 2.6vh; padding: 0;
    border-radius: 1.5vh; font-size: 1.85vh; background-color: #646282;
}
#display-panel .settings-tab {
    width: 16.2vh; height: 3.5vh; padding: .25vh .4vh .2vh .4vh; margin: 0 .75vh 0 0;
    border-radius: 1.2vh 1.2vh 0 0; background-color: #1b1b2f;
}
#display-panel #settings-tab-general { margin-left: 1.15vh; }
#display-panel .settings-mark { width: 0; height: 0; margin: 0; }
#display-panel #settings-general, #display-panel #settings-graphics {
    border-top: .13vh #716e90; padding-top: .9vh; padding-left: 19.4vh;
}
#display-panel .settings-heading {
    font-size: 3.2vh; padding: .32vh 0 .5vh 1vh; margin: 0 0 .66vh 0;
    background-color: #34315170; decorator: horizontal-gradient(#38365380 #17162900);
}
#display-panel .settings-row { min-height: 5.1vh; margin: 0 0 .48vh 3.2vh; }
#display-panel .settings-row-label { width: 32vh; }
#display-panel .settings-row button { width: 16.25vh; margin: 0 .7vh 0 0; }
#display-panel .settings-row input, #display-panel #display-resolution,
#display-panel #settings-quality-row #settings-quality-choice {
    width: 35.6vh; height: 2.64vh; padding: .26vh .65vh;
    background-color: #171629; border-color: #8581a4;
}
#display-panel #settings-quality-choice:hover, #display-panel #display-resolution:hover {
    background-color: #39334e;
}
#display-panel #settings-quality-row, #display-panel #settings-screen-row { position: relative; }
#display-panel #settings-quality-menu, #display-panel #settings-resolution-menu {
    position: absolute; top: 4.5vh; width: 37.2vh; padding: .25vh 0;
    margin: 0; background-color: #101023; border: .12vh #737293; z-index: 24;
}
#display-panel #settings-quality-menu { left: 32vh; }
#display-panel #settings-resolution-menu { left: 32vh; }
#display-panel #settings-quality-menu button, #display-panel #settings-resolution-menu button {
    display: block; width: 35.2vh; height: 2.8vh; padding: .4vh .65vh;
    margin: .15vh .2vh; text-align: center; border-radius: .15vh;
}
#display-panel .dropdown-icon {
    position: absolute; left: 66.1vh; top: 1.85vh; width: .85vh; height: .85vh; pointer-events: none;
    transform: rotate(45deg); border-right: .31vh #ada9d9; border-bottom: .31vh #ada9d9;
}
#display-panel #settings-scale-percent {
    width: 37.2vh; height: 2.45vh; padding: 0; border: 0 transparent; background-color: transparent;
}
#display-panel #settings-scale-percent slidertrack {
    height: 1.08vh; margin-top: .685vh; border-radius: .52vh; background-color: #dad9ea;
}
#display-panel #settings-scale-percent sliderbar {
    width: 2.12vh; height: 2.12vh; margin-top: .165vh; border-radius: 1.1vh; background-color: #ffffff;
}
#display-panel #settings-scale-value { color: #eeebff; font-size: 1.85vh; margin-left: 1.3vh; }
#display-panel #settings-rate-title {
    background-color: transparent; font-size: 2.15vh; padding: 0; margin: .55vh 0 0 3.2vh;
}
#display-panel .settings-row .rate-indent { padding-left: 3.2vh; width: 28.8vh; }
#display-panel .settings-row #settings-rate-30, #display-panel .settings-row #settings-rate-60,
#display-panel .settings-row #settings-rate-120, #display-panel .settings-row #settings-rate-144 {
    width: 7vh; margin-right: .83vh;
}
#display-panel #settings-rates-reset {
    width: 33vh; margin: .85vh 0 0 19.4vh; display: block;
}
#display-panel #display-status {
    color: #e6e0ff; text-align: center; font-size: 1.95vh; margin: 1.1vh 0 0 0;
}
"""

MENU = """
local qualityMenu = false
local function showQualityMenu(visible)
    qualityMenu = visible
    self:ui_visible("settings-quality-menu", visible)
    self:ui_class("settings-quality-choice", "selected", visible)
end
"""

CHOOSER = """
    if self:pressed("settings-quality-choice") then
        showResolutionMenu(false)
        showQualityMenu(not qualityMenu)
        self:ui_focus(qualityMenu and "settings-quality-" .. qualityNames[quality + 1]
                      or "settings-quality-choice")
    elseif self:pressed("settings-resolution-menu") or self:pressed("settings-mode-windowed")
        or self:pressed("settings-mode-full") or self:pressed("settings-scale-commit")
        or self:pressed("settings-vsync-on") or self:pressed("settings-vsync-off")
        or self:pressed("display-toggle") then
        showQualityMenu(false)
    end
"""


def _swap_rows(document, first, second):
    lines = document.splitlines(keepends=True)
    a, b = [[i for i, line in enumerate(lines) if f'id="{name}"' in line] for name in (first, second)]
    require(len(a) == len(b) == 1 and a[0] + 1 == b[0], "Missing adjacent graphics rows")
    index = a[0]
    require(lines[index].endswith("\n") and lines[index + 1].endswith("\n"), "Incomplete graphics row")
    lines[index], lines[index + 1] = lines[index + 1], lines[index]
    return "".join(lines)


def _document(text):
    icon = '<span id="settings-{}-arrow" class="dropdown-icon"></span>'
    buttons = "".join(f'<button id="{name}" data-action="{name}"></button>'
                      for name in reversed(QUALITY_ACTIONS))
    dropdown = (f'<button id="{CHOICE}" data-action="{CHOICE}"></button>' + icon.format('quality')
                + f'<div id="settings-quality-menu" style="display: none;">{buttons}</div>')
    require(text.count(markup()) == 1, "Missing original slider and quality row")
    trigger = 'data-action="settings-scale-commit"'
    text = replace_once(text, trigger, trigger + ' data-action-on-release="settings-scale-commit"')
    row = markup().splitlines()[0]
    choices = row[:row.index("<button")] + dropdown + "</div>"
    text = replace_once(text, row, choices)
    resolution = '<button id="display-resolution" data-action="settings-resolution-menu"></button>'
    row = '<div class="settings-row"><span class="settings-row-label" id="display-resolution-label"></span>'
    menu = '<div id="settings-resolution-menu" style="display: none;">'
    start = row + resolution + "</div>\n" + menu
    require(text.count(start) == 1, "Missing resolution row")
    end = text.index("</div>", text.index(start) + len(start))
    require(text.startswith("</div>\n</div>", end), "Incomplete resolution menu")
    text = text[:end] + "</div>" + text[end:]
    text = replace_once(text, start, row.replace("<div ", '<div id="settings-screen-row" ')
                        + resolution + icon.format("resolution") + "\n" + menu)
    text = _swap_rows(text, "settings-mode-windowed", "settings-mode-full")
    text = _swap_rows(text, "display-frame-active", "display-frame-inactive")
    for rate in ("active", "inactive"):
        field = f'class="settings-row-label" id="display-frame-{rate}-label"'
        text = replace_once(text, field, field.replace('label"', 'label rate-indent"', 1))
    return replace_once(text, "</head>", "<style>" + STYLE + "</style>\n</head>")


def _controller(text):
    marker = "local function showResolutionMenu(visible)"
    text = replace_once(text, marker, MENU + "\n" + marker)
    for marker in ("local function showSettingsTab(graphics)", "    open, displayed, saved = false, nil, nil"):
        text = replace_once(text, marker, marker + "\n    showQualityMenu(false)")
    marker = "    if reset then\n        preview = percent"
    text = replace_once(text, marker, '    self:ui_text("settings-quality-choice", '
                        'labels[qualityNames[quality + 1]][locale])\n' + marker)
    marker = "local function editOptions()"
    text = replace_once(text, marker, marker + CHOOSER.rstrip())
    marker = '        if self:pressed("settings-quality-" .. name) then'
    text = replace_once(text, marker, marker + '\n            showQualityMenu(false)\n'
                        '            self:ui_focus("settings-quality-choice")')
    return text


def desktop_panel(project, document, controller):
    """Enable the desktop selector only on an already assembled interactive project."""
    require(isinstance(project, dict) and isinstance(document, str) and isinstance(controller, str),
            "Expected project, markup and controller text")
    require(isinstance(project.get("runtime"), dict), "Missing interactive project runtime")
    inputs = project["runtime"].get("input", {})
    require(project.get("startupScene") == "assets:/boot.azurelevel"
            and isinstance(inputs, dict) and all(inputs.get(k) == [] for k in ACTIONS)
            and CHOICE not in inputs and CHOICE not in controller and CHOICE not in document,
            "Expected unmodified interactive graphics actions")
    require(re.search(r"quality, percent, optionsLocale = [012], 100, nil", controller)
            and "local function publishSavedScale()" in controller, "Missing graphics controller")
    copy = deepcopy(project)
    copy["runtime"]["input"][CHOICE] = []
    return copy, _document(document), _controller(controller)


def verify_layout(enabled, project, document, controller):
    """Match the launch receipt with the installed action and the two UI layers."""
    require(type(enabled) is bool and isinstance(project, dict) and isinstance(project.get("runtime"), dict)
            and isinstance(document, str) and isinstance(controller, str), "Invalid desktop graphics layout")
    inputs = project["runtime"].get("input")
    require(isinstance(inputs, dict), "Missing desktop graphics actions")
    if enabled:
        require(inputs.get(CHOICE) == [] and document.count(f'data-action="{CHOICE}"') == 1
                and document.count('id="settings-quality-menu"') == 1
                and controller.count(f'self:pressed("{CHOICE}")') == 1,
                "Incomplete desktop graphics layout")
    else:
        require(CHOICE not in inputs and CHOICE not in document and CHOICE not in controller,
                "Unexpected desktop graphics layout")
