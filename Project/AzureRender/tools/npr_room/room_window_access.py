"""Keep the room's window selector reachable with a pointer or keyboard."""

import argparse
import json
import re
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.story_chapters import lua_value


CLOSE = "room-window-options-close"
TOGGLE = "room-window-options-toggle"
ROW_STYLE = "#room-window-options-list button {"
HIT_TEST_LAYER = "    z-index: 1;"
OPTIONS = r'<div id="room-window-options"[^>]*>\s*((?:<button id="room-select-window-[^"]+"[^>]*>[^<]*</button>\s*)+)\s*</div>'
STYLES = """
#room-window-options {
    position: absolute; right: 255dp; bottom: 0; width: 260dp; z-index: 8;
    padding: 9dp; border-radius: 8dp; background-color: #241e37;
}
#room-window-options-list {
    max-height: 44vh; overflow-x: hidden; overflow-y: auto; scrollbar-margin: 2dp;
}
#room-window-options-list button {
    display: block; width: 92%; min-height: 23dp; margin-bottom: 4dp; text-align: left;
    tab-index: auto; nav-up: tree-order; nav-down: tree-order; nav-left: #room-window-options-close;
}
#room-window-options-toggle { tab-index: auto; nav-down: #room-window-options-close; }
#room-window-options-close { tab-index: auto; nav-down: tree-order; nav-up: #room-window-options-toggle; }
#ambient-panel #room-window-options button:focus-visible,
#ambient-panel #room-window-options-toggle:focus-visible { background-color: #795c91; }
#room-window-options-list scrollbarvertical { width: 10dp; background-color: #3e334e; }
#room-window-options-list scrollbarvertical sliderbar { background-color: #aa8fba; border-radius: 4dp; }
"""
MENU_LABELS = [
    ["窓の景色", "Window views", "窗景选项", "窗景選項", "Vistas da janela", "창문 풍경", "Виды из окна"],
    ["閉じる", "Close", "关闭", "關閉", "Fechar", "닫기", "Закрыть"],
]


def install_viewport(document):
    match, = re.finditer(OPTIONS, document)
    content = ('<div id="room-window-options" style="display: none;">'
               f'<button id="{CLOSE}" data-action="{CLOSE}">Close</button>'
               f'<div id="room-window-options-list">{match[1]}</div></div>')
    document = replace_once(document, match[0], content)
    before, after = document.rsplit("</style>", 1)
    return stack_window_rows(before + STYLES + "</style>" + after)


def stack_window_rows(document):
    """Put the option buttons above their scroll container for pointer hits."""
    layered = ROW_STYLE + "\n" + HIT_TEST_LAYER
    if layered in document:
        return document
    return replace_once(document, ROW_STYLE, layered)


def install_navigation(program):
    marker = "local window_list_open = false"
    program = replace_once(program, marker, marker + "\nlocal window_menu_language\nlocal window_menu_labels = "
                           + lua_value(MENU_LABELS))
    anchor = '''    if self:pressed("room-window-options-toggle") then
        window_list_open = not window_list_open
        self:ui_visible("room-window-options", window_list_open)
    end'''
    return replace_once(program, anchor, '''    local language = self:read_save("room-language")
    local index = type(language) == "table" and language[1] == 1 and language[2] or 3
    if index ~= window_menu_language then
        window_menu_language = index
        self:ui_text("room-window-options-toggle", window_menu_labels[1][index] or window_menu_labels[1][3])
        self:ui_text("room-window-options-close", window_menu_labels[2][index] or window_menu_labels[2][3])
    end
    if self:pressed("room-window-options-toggle") or self:pressed("room-window-options-close")
        or (window_list_open and self:pressed("ambient-toggle")) then
        window_list_open = self:pressed("room-window-options-toggle") and not window_list_open
        self:ui_visible("room-window-options", window_list_open)
        if window_list_open then
            self:ui_reset_scroll("room-window-options-list")
            self:ui_focus("room-window-options-close")
        elseif not self:pressed("ambient-toggle") then
            self:ui_focus("room-window-options-toggle")
        end
    end''')


def install(room):
    path = room / "project.azureproject"
    document = room / "assets/timer.rml"
    controller = room / "assets/ambient.lua"
    if any(item.stat().st_nlink != 1 for item in (path, document, controller)):
        raise ValueError("Writable window selector inputs must be independent")
    project = json.loads(path.read_bytes())
    actions = project["runtime"]["input"]
    if TOGGLE not in actions:
        raise ValueError("Expected an existing window catalogue")
    markup = document.read_text(encoding="utf-8")
    if CLOSE in actions:
        markup = stack_window_rows(markup)
    else:
        markup = install_viewport(markup)
        program = install_navigation(controller.read_text(encoding="utf-8"))
        controller.write_text(program, encoding="utf-8", newline="\n")
        actions[CLOSE] = []
    old_doc = digest(document)
    document.write_text(markup, encoding="utf-8", newline="\n")
    write(path, project)
    update_ui_receipts(room, documentSHA256=(old_doc, digest(document)))
    catalogue = room / "window-catalog-assembly.json"
    result = json.loads(catalogue.read_bytes())
    result.update(menuSHA256=digest(document), projectSHA256=digest(path), scriptSHA256=digest(controller))
    write(catalogue, result)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--room", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    with room_copy(args.room.resolve(), args.output.resolve()) as staged:
        selector = args.room / "window-catalog-assembly.json"
        (staged / selector.name).write_bytes(selector.read_bytes())
        install(staged)
