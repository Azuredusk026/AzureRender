"""Mount all five original book arrangements and their picker in the playable room."""
import argparse
from pathlib import Path
import shutil
import tempfile

from tools.npr_room.build_city_window import json_file
from tools.npr_room.build_story_book_room import EXAMPLE, FACTORY, LANGUAGE, MASTER, source_layouts, stage_geometry
from tools.npr_room.catalog_storage import publish_directory
from tools.npr_room.pbr_materials import write
from tools.npr_room.reference_inventory import digest
from tools.npr_room.room_geometry import copy_room_asset
from tools.npr_room.room_language import FIELDS, ui_strings
from tools.npr_room.skinned_mesh_export import UnityScene
from tools.npr_room.story_chapters import lua_value
from tools.npr_room.window_scene_inventory import ROOM_SCENE


def replace_once(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError(f"Expected one room integration point: {anchor}")
    return text.replace(anchor, replacement)


def integrate(script, layouts, default, prerequisite, labels):
    if "local story_book_layouts =" in script or "new_room_book_menu(" in script:
        raise ValueError("Book layouts are already mounted in this room")
    prefix = [(EXAMPLE / name).read_text(encoding="utf-8") for name in ("story-book-layout.lua", "book-menu.lua")]
    prefix.extend(["local roomBookMenu", "local story_book_layouts = " + lua_value(layouts),
                   "local story_book_labels = " + lua_value(labels), FACTORY,
                   "    local books = new_story_book_layout(self, story_book_layouts, "
                   + lua_value(default) + ", " + lua_value(prerequisite) + ", 1)",
                   "    roomBookMenu = new_room_book_menu(self, books, roomLanguage, story_book_labels)"])
    script = replace_once(script, FACTORY, "\n".join(prefix))
    script = replace_once(script, LANGUAGE, LANGUAGE[:-1] + ", books)")
    anchor = "        if selfTalk then selfTalk:interrupted() end\n        return"
    script = replace_once(script, anchor, "        if roomBookMenu then roomBookMenu:close() end\n" + anchor)
    return replace_once(script, "    local voicedWork = 0", "    if roomBookMenu then roomBookMenu:update(languageChanged) end\n    local voicedWork = 0")


def menu_labels(rows, category):
    keys = dict(category=category, locked="ui_decoration_locked_contents")
    strings = ui_strings(rows, keys.values())
    return {name: [strings[key][field] for field in FIELDS] for name, key in keys.items()}


def menu_document(document, skins):
    styles = """
#books-open { position: absolute; left: 134dp; top: 16dp; padding: 6dp 10dp; color: white; background-color: #34434f; }
#books-panel { position: absolute; left: 134dp; top: 43dp; padding: 8dp; color: white; background-color: #17242e; }
#books-options button { display: inline-block; width: 30dp; padding: 5dp 2dp; margin-right: 3dp; text-align: center; color: white; background-color: #34434f; }
"""
    buttons = []
    for i, skin in enumerate(skins, 1):
        color = skin["IconColor1"]
        rgb = "".join(f"{round(color[key] * 255):02x}" for key in ("r", "g", "b"))
        name = f"book-layout-{i}"
        buttons.append(f'<button id="{name}" data-action="{name}" style="border-bottom: 3dp #{rgb};">{i}</button>')
    panel = ('<button id="books-open" data-action="books-open"></button>\n<div id="books-panel" style="display: none;">'
             '<div id="books-locked"></div><div id="books-options">' + "".join(buttons) + '</div></div>')
    return replace_once(replace_once(document, "</style>", styles + "</style>"), "<body>", "<body>\n" + panel)


def stage(source, catalog, room, output):
    if output.exists() or output.resolve().is_relative_to(room.resolve()):
        raise ValueError("Expected a fresh room outside the source project")
    locks = catalog / "source-lock"
    scene_file, master_file = source / ROOM_SCENE, source / MASTER
    if digest(scene_file) != json_file(locks / "window-scenes.json")["roomSceneSHA256"]:
        raise ValueError("Expected the locked room scene")
    scene = UnityScene(scene_file)
    master = UnityScene(master_file).read(11400000)
    changer, default, groups = source_layouts(scene, master)
    unlocks = json_file(locks / "unlock-catalog.json")["decoration"]
    prerequisites = {(unlocks[k]["policy"], unlocks[k]["scenario"]) for k in groups}
    if prerequisites != {("scenario", "later_01")}:
        raise ValueError("Unexpected book decoration unlock rules")
    category, = (c for c in master["DecorationCategories"] if c["CategoryType"] == 4)
    model, = (m for m in master["DecorationModels"] if m["CategoryType"] == 4)
    skins = [s for s in master["DecorationSkins"] if s["ModelType"] == model["ModelType"]]
    if model["ModelType"] != 4001 or [skin["SkinType"] for skin in skins] != list(range(7, 12)):
        raise ValueError("Expected book layout model 4001 and its original ordered skins")
    labels = menu_labels(json_file(locks / "story-inventory.json")["localization"], category["CategoryNameLocalizeID"])
    with tempfile.TemporaryDirectory(dir=output.parent) as staging:
        project = Path(staging) / "room"
        shutil.copytree(room, project, copy_function=copy_room_asset, ignore=shutil.ignore_patterns(".azure"))
        assets = project / "assets"
        level_file = assets / "room.azurelevel"
        level = json_file(level_file)
        layouts, geometry, textures = stage_geometry(source, catalog, assets, level, scene, groups, default)
        write(level_file, level)
        script = assets / "pomodoro.lua"
        script.write_text(integrate(script.read_text(encoding="utf-8"), layouts, default, "later_01", labels),
                          encoding="utf-8", newline="\n")
        document = assets / "timer.rml"
        document.write_text(menu_document(document.read_text(encoding="utf-8"), skins), encoding="utf-8", newline="\n")
        descriptor = project / "project.azureproject"
        game = json_file(descriptor)
        actions = ["books-open", *(f"book-layout-{i}" for i in range(1, 6))]
        if set(actions).intersection(game["runtime"]["input"]):
            raise ValueError("Book menu input already registered")
        game["runtime"]["input"].update({a: [] for a in actions})
        write(descriptor, game)
        write(project / "book-decoration-receipt.json", dict(
            changer=changer, default=default, prerequisite="later_01", layouts=layouts, geometry=geometry,
            textures=textures, sourceGroups=groups, sceneSHA256=digest(scene_file), masterSHA256=digest(master_file),
            unlocksSHA256=digest(locks / "unlock-catalog.json"), levelSHA256=digest(level_file),
            controllerSHA256=digest(script), documentSHA256=digest(document),
        ))
        publish_directory(project, output)


if __name__ == "__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    for name in ("source", "catalog", "room", "output"):
        cli.add_argument("--" + name, type=Path, required=True)
    stage(**vars(cli.parse_args()))
