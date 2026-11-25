"""Assemble original notebook and task entry buttons in a normal room project."""
import argparse
import json
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_ui_sprites import stage_images


STYLES = Path(__file__).resolve().parents[2] / "examples/npr-room/assets/room-tool-icons.rcss"
SPRITES = (
    ("375fdf4dcb3528b4eb402900c5da95a7", "tool-back.png"),
    ("f790eff5fbee3d14da433ecc33a8dd57", "tool-back-active.png"),
    ("be5d4c1039891fa4596d5d9b415a2f93", "notes-face.png"),
    ("3fcb523014ff3f6419bb97fe272a164e", "notes-face-active.png"),
    ("838e24378535ded48b0664c07bfa5d67", "todo-face.png"),
    ("f28223dc3545a6345963f4b2559ff681", "todo-face-active.png"),
    ("1d4f5401280f3fb4f86821e659378e1d", "tool-focus.png"),
)


def face(name, active):
    suffix = "-active" if active else ""
    return (f'<img class="room-tool-face" src="tool-back{suffix}.png"/>'
            f'<img class="room-tool-face" src="{name}-face{suffix}.png"/>')


def bind(document, assets, name):
    prefix = f'<button id="{name}-toggle"'
    if document.count(prefix) != 1:
        raise ValueError(f"Expected one {name} entry")
    start = document.index(prefix)
    end = document.index("</button>", start)
    tag, label = document[start:end].split(">", 1)
    if not label or "<" in label:
        raise ValueError(f"Expected the text entry for {name}")
    body = (face(name, False) + f'<span class="room-tool-hover">{face(name, True)}</span>'
            + f'<span id="{name}-icon-active" style="display: none;">{face(name, True)}</span>')
    program = assets / (name + ".lua")
    text = program.read_text(encoding="utf-8")
    for state in ("false", "open"):
        marker = f'self:ui_visible("{name}-panel", {state})'
        if text.count(marker) != 1:
            raise ValueError(f"Missing {name} panel transition: {state}")
        line = next(line for line in text.splitlines() if marker in line)
        indent = line[:len(line) - len(line.lstrip())]
        text = text.replace(line, line + f'\n{indent}self:ui_visible("{name}-icon-active", {state})')
    program.write_text(text, encoding="utf-8", newline="\n")
    return document[:start] + tag + f' aria-label="{label}">' + body + document[end:]


def stage(room, output, inventory):
    if output.resolve().is_relative_to(room.resolve()) or output.exists():
        raise ValueError("Use a new project directory outside the input room")
    with tempfile.TemporaryDirectory(dir=output.parent) as temp:
        project = Path(temp) / "room"
        assets = project / "assets"
        shutil.copytree(room / "assets", assets, copy_function=copy_room_asset,
                        ignore=shutil.ignore_patterns(".azure"))
        shutil.copyfile(room / "project.azureproject", project / "project.azureproject")
        for receipt in room.glob("*-receipt.json"):
            shutil.copyfile(receipt, project / receipt.name)
        rml = assets / "timer.rml"
        original = digest(rml)
        document = rml.read_text(encoding="utf-8")
        for name in ("notes", "todo"):
            document = bind(document, assets, name)
        if document.count("</style>") != 1:
            raise ValueError("Expected a single room style block")
        rml.write_text(document.replace("</style>", STYLES.read_text(encoding="utf-8") + "</style>"),
                       encoding="utf-8", newline="\n")
        images = stage_images(assets, inventory, SPRITES)
        result = {"schemaVersion": 1, "images": images, "inputDocumentSHA256": original,
                  "documentSHA256": digest(rml), "notesSHA256": digest(assets / "notes.lua"),
                  "todoSHA256": digest(assets / "todo.lua")}
        write(project / "room-tool-icons-receipt.json", result)
        # This room carries the opening route forward with the new composite UI document.
        opening = project / "opening-story-room-receipt.json"
        if opening.is_file():
            previous = json.loads(opening.read_bytes())
            if previous["documentSHA256"] == original:
                previous["documentSHA256"] = digest(rml)
                write(opening, previous)
        publish_directory(project, output)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for field in ("room", "output", "inventory"):
        parser.add_argument("--" + field, required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps(stage(args.room, args.output, args.inventory)))
