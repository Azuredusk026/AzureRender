"""Install the source-backed Windows settings entry in a display-enabled room."""
import argparse
import json
from pathlib import Path
import re

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_language import FIELDS
from tools.npr_room.room_ui_project import replace_once, room_copy
from tools.npr_room.room_ui_sprites import stage_images, tile_panel
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.window_settings_room import display_localization, install


ASSETS = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
SPRITES = (
    ("fc35f64ce6613f24b9395347ff1164fb", "settings-back.png"),
    ("9ff5fe60e2554b848979601ffd314006", "settings-gear.png"),
    ("5aba37c82970810479907774a3bb6a0c", "settings-back-active.png"),
    ("842d4222519925b4ba8cd4bb53a637cd", "settings-gear-active.png"),
    ("ee74a86ec6b0a5f4f8c3366856c2cc57", "settings-close.png"),
    ("3eb486829753c85488834f38aeee6dcb", "settings-close-hover.png"),
    ("c0a9a2fb3b546c540b4b7d39d9ea1af4", "settings-panel.png"),
    ("60dba738a60dafe4e82554e388eebc56", "settings-tab.png"),
    ("7c5169b8d5f35854bbe234d4eb81c8ea", "settings-tab-hover.png"),
    ("fac983fd436f0f547b0872413d28c40e", "settings-tab-active.png"),
    ("5048cc908f0e03c42952aa4d0341d4b6", "settings-choice.png"),
    ("c47c0afe8abf2de4e87ef3f30c9035e6", "settings-choice-active.png"),
    ("e9a6713b6ee9c27419d673aaea49de27", "settings-heading.png"),
    ("7929fda0072be114a9699ec8d3a09999", "settings-arrow.png"),
)


def controls(program, inventory, *, native_skin=False):
    rows = {r["ID"]: r for r in json.loads(inventory.read_bytes())["localization"]}
    keys = {"settings": "ui_setting_title", "general": "ui_setting_general_title",
            "graphics": "ui_setting_graphics_title", "fps": "ui_setting_franerate_title",
            "full": "ui_setting_windowmode_fullscreen", "windowed": "ui_setting_windowmode_windowed",
            "on": "ui_global_on", "off": "ui_global_off", "custom": "ui_setting_window_resolution_custom"}
    names = {key: [rows[source][field] for field in FIELDS] for key, source in keys.items()}
    ids = {"settings-title": "settings", "settings-general-label": "general", "settings-general-heading": "general",
           "settings-graphics-label": "graphics", "settings-graphics-heading": "graphics", "settings-rate-title": "fps",
           "settings-mode-full-label": "full", "settings-mode-windowed-label": "windowed",
           "settings-vsync-on-label": "on", "settings-vsync-off-label": "off", "settings-resolution-3": "custom"}
    if native_skin:
        ids["settings-gear-title"] = "settings"
    bindings = f"local tabNames = {lua_value(names)}\nlocal settingsTextKeys = {lua_value(ids)}\n"
    program = bindings + (ASSETS / "graphics-tabs.lua").read_text(encoding="utf-8") + "\n" + program
    marker = 'self:ui_text("display-toggle", label("display", "Display"))'
    program = replace_once(program, marker, 'drawTabLabels(locale)')
    marker = "if displayedVsync ~= vsync then"
    program = replace_once(program, marker, marker + '\n        self:ui_visible("settings-vsync-on-mark", vsync)'
                           + '\n        self:ui_visible("settings-vsync-off-mark", not vsync)')
    marker = '    self:ui_visible("display-resolution-row", value[2] == 0)'
    program = replace_once(program, marker, marker + '\n    self:ui_visible("settings-mode-windowed-mark", value[2] == 0)'
                           + '\n    self:ui_visible("settings-mode-full-mark", value[2] == 1)')
    marker = 'elseif self:pressed("display-vsync") then'
    program = replace_once(program, marker, 'elseif changeVsync(window:get(component, "vsync") == true) then')
    marker = '    local proposed'
    program = replace_once(program, marker, marker + '\n    local chosen = open and resolutionChoice()')
    marker = 'self:ui_visible("display-panel", false)'
    program = replace_once(program, marker, marker + '\n    self:ui_visible("settings-in-use", false)')
    marker = 'self:ui_visible("display-panel", open)'
    program = replace_once(program, marker, marker + '\n        self:ui_visible("settings-in-use", open)\n        if open then showSettingsTab(graphicsTab) end')
    marker = '        if self:pressed("display-mode") then'
    program = replace_once(program, marker, '''        if self:pressed("settings-tab-general") then showSettingsTab(false)
        elseif self:pressed("settings-tab-graphics") then showSettingsTab(true)
        elseif self:pressed("settings-resolution-menu") and value[2] == 0 then showResolutionMenu(not resolutionMenu)
        elseif chosen and resolutionMenu and value[2] == 0 then
            showResolutionMenu(false)
            if chosen ~= value[3] then proposed = {1, value[2], chosen, value[4]} end
        elseif changeMode(value[2]) then
            showResolutionMenu(false)''')

    if native_skin:
        program = replace_once(program, '        if open then showSettingsTab(graphicsTab) end', """        if open then
            showSettingsTab(graphicsTab)
            self:ui_focus(graphicsTab and "settings-tab-graphics" or "settings-tab-general")
        else
            self:ui_focus("display-toggle")
        end""")
        program = replace_once(program, 'then showResolutionMenu(not resolutionMenu)', """then
            showResolutionMenu(not resolutionMenu)
            self:ui_focus(resolutionMenu and string.format("settings-resolution-%d", value[3]) or "display-resolution")""")
        program = replace_once(program, '            if chosen ~= value[3]', '''            self:ui_focus("display-resolution")
            if chosen ~= value[3]''')
        program = program.replace('self:ui_visible("settings-in-use", false)', '').replace(
            'self:ui_visible("settings-in-use", open)', '')
    return program


SETTINGS_ACTIONS = (
    "settings-tab-general", "settings-tab-graphics", "settings-mode-full", "settings-mode-windowed",
    "settings-vsync-on", "settings-vsync-off", "settings-resolution-menu",
    *(f"settings-resolution-{i}" for i in range(4)),
)


def add_settings_actions(project):
    actions = project["runtime"]["input"]
    if any(name in actions for name in SETTINGS_ACTIONS):
        raise ValueError("Room already binds settings actions")
    actions.update({name: [] for name in SETTINGS_ACTIONS})


def install_native(room, project, scene, document, inventory):
    files = install(project, scene, document, localization=display_localization(room, inventory), room_surface=True)
    files["display.lua"] = controls(files["display.lua"], inventory, native_skin=True)
    add_settings_actions(project)
    return files


def stage(room, output, inventory):
    stock = (ASSETS / "window-settings.rml").read_text(encoding="utf-8").split("</style>\n", 1)[1].strip()
    view = (ASSETS / "graphics-panel.rml").read_text(encoding="utf-8")
    pattern = r'\bid="([^"]+)"'
    missing = set(re.findall(pattern, stock)) - set(re.findall(pattern, view))
    if missing:
        raise ValueError(f"Missing existing display controls: {sorted(missing)}")
    with room_copy(room, output) as project:
        assets = project / "assets"
        rml = assets / "timer.rml"
        original = digest(rml)
        document = replace_once(rml.read_text(encoding="utf-8"), stock, "")
        # Keep the gear and its panel under normal room visibility during a story.
        anchor = '<div id="opening-room-facilities">' if 'id="opening-room-facilities"' in document else "<body>"
        document = replace_once(document, anchor, anchor + "\n" + view)
        styles = (ASSETS / "graphics-panel.rcss").read_text(encoding="utf-8")
        rml.write_text(replace_once(document, "</style>", styles + "</style>"), encoding="utf-8", newline="\n")
        script = assets / "display.lua"
        script.write_text(controls(script.read_text(encoding="utf-8"), inventory), encoding="utf-8", newline="\n")
        path = project / "project.azureproject"
        descriptor = json.loads(path.read_bytes())
        add_settings_actions(descriptor)
        write(path, descriptor)
        images = stage_images(assets, inventory, SPRITES)
        tile_panel(assets, inventory, images, "settings-panel.png", "settings-panel-tiled.png", 1210, 906, 15)
        result = {"schemaVersion": 1, "inputDocumentSHA256": original, "documentSHA256": digest(rml),
                  "projectSHA256": digest(path), "scriptSHA256": digest(script), "images": images}
        write(project / "settings-interface-receipt.json", result)
        for name in ("opening-story-room-receipt.json", "room-tool-icons-receipt.json"):
            path = project / name
            if path.exists():
                previous = json.loads(path.read_bytes())
                if previous.get("documentSHA256") == original:
                    previous["documentSHA256"] = digest(rml)
                    write(path, previous)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("room", "output", "inventory"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(stage(args.room, args.output, args.inventory)))
