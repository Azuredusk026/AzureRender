"""Bind the Recovery notebook to the room's existing note and save actions."""
import json
from pathlib import Path
import re

from tools.npr_room.pbr_materials import write
from tools.npr_room.room_language import FIELDS
from tools.npr_room.room_ui_project import replace_once
from tools.npr_room.room_ui_sprites import stage_images


ASSETS = Path(__file__).resolve().parents[2] / "examples/npr-room/assets"
ROWS = 10
SPRITES = (
    ("6884c689c1e05974c83ddfedf31fb917", "notebook-panel.png"),
    ("bd531a5972c6fd84f8441d7e5b79142a", "notebook-handle.png"),
    ("bf792f0591e711049b2cfda410b00792", "notebook-handle-hover.png"),
    ("ee74a86ec6b0a5f4f8c3366856c2cc57", "notebook-close.png"),
    ("3eb486829753c85488834f38aeee6dcb", "notebook-close-hover.png"),
    ("5b3ddf60409d4c44b81937b24933b221", "notebook-add.png"),
    ("71bcf2c68e534f34fa84a9c1756fc8c8", "notebook-add-hover.png"),
    ("5048cc908f0e03c42952aa4d0341d4b6", "notebook-row.png"),
    ("c47c0afe8abf2de4e87ef3f30c9035e6", "notebook-row-hover.png"),
    ("6724740fdd77dff45b4c469645765197", "notebook-rule.png"),
)


def bind_page_actions(project):
    path = project / "project.azureproject"
    descriptor = json.loads(path.read_bytes())
    inputs = descriptor["runtime"]["input"]
    for index in range(1, ROWS + 1):
        name = f"notebook-select-{index}"
        if name in inputs:
            raise ValueError(f"Room already binds {name}")
        inputs[name] = []
    write(path, descriptor)


def row(index):
    name = f"notebook-row-{index}"
    return (f'<button class="notebook-row" id="{name}" data-action="notebook-select-{index}">'
            f'<img class="notebook-row-mark" id="{name}-active" src="notebook-row-hover.png"/>'
            f'<span class="notebook-row-label" id="{name}-label"></span></button>')


def replace_panel(document, panel):
    marker = '<div id="notes-panel"'
    if document.count(marker) != 1:
        raise ValueError("Expected one room notebook")
    start = document.index(marker)
    depth = 0
    for match in re.finditer(r"</?div\b[^>]*>", document[start:]):
        depth += -1 if match.group().startswith("</") else 1
        if depth == 0:
            end = start + match.end()
            old_ids = set(re.findall(r'\bid="([^"]+)"', document[start:end]))
            new_ids = set(re.findall(r'\bid="([^"]+)"', panel))
            if old_ids - new_ids:
                raise ValueError(f"Unbound notebook controls: {sorted(old_ids - new_ids)}")
            return document[:start] + panel + document[end:]
    raise ValueError("Unclosed room notebook")


def bind_notebook(document, assets, inventory):
    rows = "\n".join(row(index) for index in range(1, ROWS + 1))
    panel = (ASSETS / "notebook-panel.rml").read_text(encoding="utf-8")
    document = replace_panel(document, replace_once(panel, "<!-- NOTEBOOK_ROWS -->", rows))
    styles = (ASSETS / "notebook-panel.rcss").read_text(encoding="utf-8")
    document = replace_once(document, "</style>", styles + "</style>")
    strings = {r["ID"]: r for r in json.loads(inventory.read_bytes())["localization"]}
    source = f"local notebookRows = {ROWS}\n"
    for var, key in (("notebookTitles", "ui_guide_note"), ("notebookAdd", "ui_note_add"),
                     ("notebookDefaultTitles", "ui_note_init_title")):
        words = [json.dumps(strings[key][lang], ensure_ascii=False) for lang in FIELDS]
        source += f"local {var} = {{" + ", ".join(words) + "}\n"
    source += (ASSETS / "notebook-list.lua").read_text(encoding="utf-8")
    script = assets / "notes.lua"
    old = script.read_text(encoding="utf-8")
    old, count = re.subn(r'(\{(?:1|nextId), )"New Page"(, ""\})',
                         r'\1notebookDefaultTitles[notebookLanguage()]\2', old)
    if count < 2 or '"New Page"' in old:
        raise ValueError("Expected default notebook titles only at page creation")
    old = source + "\n" + old
    old = replace_once(old, "local function showPage()",
                       "local function showPage()\n    drawNotebookList(pages, selected)")
    marker = '        if self:pressed("notes-new") then addPage()'
    old = replace_once(old, marker, '        local target = clickedNotebookPage()\n'
                       '        if target then selectPage(target)\n'
                       '        elseif self:pressed("notes-new") then addPage()')
    # Selecting a page delegates the dirty draft and write-failure handling to selectPage().
    marker = 'elseif self:pressed("notes-save") then savePage()'
    old = replace_once(old, marker, marker.replace("then savePage()", "then\n"
                       "            if savePage() then drawNotebookList(pages, selected) end"))
    script.write_text(old, encoding="utf-8", newline="\n")
    return document, stage_images(assets, inventory, SPRITES)
