"""Install player-facing controls on the cumulative room."""

import argparse
import json
import re
from pathlib import Path

from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_atlas_compatibility import STYLE as ATLAS_STYLE
from tools.npr_room.room_dashboard import ASSETS
from tools.npr_room.room_ui_project import replace_once, room_copy, update_ui_receipts
from tools.npr_room.room_workstation import apply_theme
from tools.npr_room.story_chapters import lua_value


BOOK_ACTIONS = ("books-open", *(f"book-layout-{index}" for index in range(1, 6)))
BOOK_LEGEND = {
    "category": ["本棚", "Bookshelf", "书架", "書架", "Estante", "책장", "Книжная полка"],
    "locked": [
        "後日談を読むと解放されます", "Available after the epilogue", "完成后日谈后开放",
        "完成後日談後開放", "Disponível após o epílogo", "후일담을 완료하면 열립니다",
        "Открывается после эпилога",
    ],
}
BOOK_STYLE = """
#books-open {
    position: absolute; left: 25vh; bottom: 4.5vh; border-radius: 1.25vh;
    padding: .65vh 1.1vh; background-color: #2d2543ef; color: #ffedcf; tab-index: auto;
}
#books-panel {
    position: absolute; left: 25vh; bottom: 9.1vh; z-index: 8;
    padding: 1.2vh; background-color: #282039f5; color: #ffedcf; border-radius: .9vh;
}
#books-options button { min-width: 3.7vh; margin-right: .4vh; background-color: #3c304d; tab-index: auto; }
#books-open:hover, #books-open:focus, #books-options button:hover, #books-options button:focus {
    background-color: #6b537d;
}
"""


def remove_atlas_diagnostics(document, program, actions):
    """Remove inspection controls, sprite styles and runtime hooks from a release room."""
    document = document.replace(ATLAS_STYLE, "")
    document = re.sub(r'@spritesheet compatibility\s*\{[^}]*\}\s*', "", document)
    document = re.sub(r'<button id="atlas-compat-switch"[^>]*>[^<]*</button>\s*', "", document)
    document = re.sub(r'<span class="atlas-compat-witness"[^>]*>(?:<img[^>]*?/>)+</span>', "", document)
    document = re.sub(r' class="atlas-compat-control"(?=[ >])', "", document)
    document = document.replace(" atlas-compat-control", "")
    program = program.replace("local atlasCompatibility = false\n", "")
    program = re.sub(r'(?m)^    if self:pressed\("atlas-compat-toggle"\) then\n'
                     r'[^\n]*\n[^\n]*\n    end\n', "", program)
    program = re.sub(r'(?m)^\s*\w+:ui_class\("[^"]+", "atlas-compat-on", [^\n]+\)\n', "\n", program)
    actions.pop("atlas-compat-toggle", None)
    if any(key in document for key in ("atlas-compat", "room-compatibility-atlas.png")) or "atlas-compat" in program:
        raise ValueError("Unread diagnostic markup or controller hook")
    return document, program


def install_books(document, program, actions):
    """Expose the existing bookshelf selector and its authored progression check."""
    opener = '<div id="opening-room-facilities">'
    options = "".join(f'<button id="{key}" data-action="{key}">{index}</button>'
                      for index, key in enumerate(BOOK_ACTIONS[1:], 1))
    panel = ('<button id="books-open" data-action="books-open"></button>'
             '<div id="books-panel" style="display: none;">'
             '<div id="books-locked"></div><div id="books-options">' + options + '</div></div>')
    document = replace_once(document, opener, opener + panel)
    before, after = document.rsplit("</style>", 1)
    document = before + BOOK_STYLE + "</style>" + after
    factory = "local function new_room_opening(roomLanguage, level, setMotion)"
    mount = 'new_story_book_layout(self, story_book_layouts, "Book_1", "later_01", 1)'
    program = replace_once(program, mount, "books")
    menu = (ASSETS / "book-menu.lua").read_text(encoding="utf-8")
    prepare = (menu + "\nlocal roomBookMenu\nlocal roomBookLabels = " + lua_value(BOOK_LEGEND) + "\n"
               + factory + "\n    local books = " + mount + "\n"
               "    roomBookMenu = new_room_book_menu(self, books, roomLanguage, roomBookLabels)")
    program = replace_once(program, factory, prepare)
    returning = '        if selfTalk then selfTalk:interrupted() end\n        return\n    end\n    if roomToolbar then'
    program = replace_once(program, returning, '        if roomBookMenu then roomBookMenu:close() end\n' + returning)
    tick = "    local voicedWork = 0"
    program = replace_once(program, tick, "    if roomBookMenu then roomBookMenu:update(languageChanged) end\n" + tick)
    if any(key in actions for key in BOOK_ACTIONS):
        raise ValueError("Bookshelf actions already present")
    actions.update({key: [] for key in BOOK_ACTIONS})
    return document, program


def install(room, atlas_diagnostics=False):
    """Write the interface into an independent cumulative room directory."""
    project = room / "project.azureproject"
    document = room / "assets/timer.rml"
    controller = room / "assets/pomodoro.lua"
    if any(path.stat().st_nlink != 1 for path in (project, document, controller)):
        raise ValueError("Writable room files must be independent")
    descriptor = json.loads(project.read_bytes())
    actions = descriptor["runtime"]["input"]
    markup = document.read_text(encoding="utf-8")
    program = controller.read_text(encoding="utf-8")
    if not atlas_diagnostics:
        markup, program = remove_atlas_diagnostics(markup, program, actions)
    elif ("atlas-compat-toggle" not in actions or 'id="atlas-compat-switch"' not in markup
          or not (room / "assets/room-compatibility-atlas.png").is_file()):
        raise ValueError("Atlas diagnostics require a room with the diagnostic atlas and its input action")
    if "room-timer-inset" not in markup:
        markup = apply_theme(markup)
    markup, program = install_books(markup, program, actions)
    if len(program.encode("utf-8")) > 2**20:
        raise ValueError("Room script exceeds the runtime byte limit")
    old_doc, old_script = digest(document), digest(controller)
    document.write_text(markup, encoding="utf-8", newline="\n")
    controller.write_text(program, encoding="utf-8", newline="\n")
    write(project, descriptor)
    if not atlas_diagnostics:
        (room / "assets/room-compatibility-atlas.png").unlink(missing_ok=True)
    update_ui_receipts(room, documentSHA256=(old_doc, digest(document)), scriptSHA256=(old_script, digest(controller)))
    write(room / "room-player-entries-receipt.json", {
        "atlasDiagnostics": atlas_diagnostics, "bookshelfGate": "later_01", "actions": list(BOOK_ACTIONS),
        "documentSHA256": digest(document), "scriptSHA256": digest(controller), "projectSHA256": digest(project),
    })


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--room", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--atlas-diagnostics", action="store_true")
    options = parser.parse_args()
    with room_copy(options.room.resolve(), options.output.resolve()) as staged:
        catalog = options.room / "window-catalog-assembly.json"
        if catalog.is_file():
            (staged / catalog.name).write_bytes(catalog.read_bytes())
        install(staged, options.atlas_diagnostics)
