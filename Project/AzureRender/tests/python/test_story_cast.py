"""Exercise cast ownership, replacement and staging with the native Story workspace."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import ctypes
import os
from pathlib import Path
import shutil

from graph_input import GraphHost, open_panel, show_story_and_scene
from test_editor_publish_receipt import digest, fill, screenshot, seed_pipeline_cache
from test_story_variables import read, write


MAPPING = {"lin": "twin-body", "lips": "twin-lips", "eyelids": "twin-eyes"}


def reserve_sprites(scene):
    """Give only the scratch project a second, cooler set of sprites."""
    data = read(scene)
    items = data["items"]
    assert not set(MAPPING.values()).intersection(item["id"] for item in items)
    items.extend([dict(item, id=MAPPING[item["id"]], color="#a2bdff") for item in items if item["id"] in MAPPING])
    write(scene, data)


def exercise(host, home, proof, stock, instance):
    assets = home/"assets"
    main, chapter, scene = assets/"story.azluadata", assets/"chapters/night.azluadata", assets/"lookout.azure2d"
    files = {p: digest(p) for p in assets.rglob("*") if p.is_file() and p.suffix != ".azmeta"}
    before = (main.read_bytes(), chapter.read_bytes(), scene.read_bytes())
    initial_art, initial_book = read(scene), read(main)["value"]

    def click(key):
        key = key if key.startswith(("menu.", "tab.")) else "story.cast." + key
        widgets = host.workspace()["widgets"]
        assert key in widgets, (key, [k for k in widgets if k.startswith("story.cast.")])
        host.click(key)
        proof["actions"].append(key)
        assert not host.workspace()["uiErrors"], host.workspace()["uiErrors"]

    def enter(key, value):
        target = "story.cast." + key
        fill(host, target, value)
        proof["actions"].append([target, value])

    def shot(label):
        proof["pictures"][label] = digest(screenshot(host, label))

    def select(key):
        host.click("story.overflow")
        click("open")
        click("row." + key)

    def submit():
        click("apply")
        assert "story.cast.apply" not in host.workspace()["widgets"], "Cast edit did not close"

    def contents():
        return main.read_bytes(), chapter.read_bytes(), scene.read_bytes()

    def history(action, expected):
        click("menu.Edit")
        click("menu." + action.title())
        assert contents() == expected, action

    def line():
        return next(item for item in read(chapter)["value"]["nodes"] if item["id"] == "call")

    def expression(key):
        click("face")
        click("face." + key)

    open_panel(host, "story-writing", "story.graph.search")
    fill(host, "story.graph.search", "call")
    assert host.edit("workbench.sequence")["node"] == "call"
    plan = host.edit("story.cast.plan", source="lin")
    proof["plan"] = plan
    assert [row["variants"] for row in plan["requirements"]] == [0, 2, 1]
    assert "harbour" not in {row["id"] for row in plan["available"]}
    select("lin")
    click("copy")
    if stock:
        click("existing")
        assert not plan["canCopy"]
        click("apply")
        assert "story.cast.apply" in host.workspace()["widgets"]
        shot("cast-capacity")
        click("cancel")
        assert all(digest(p) == expected for p, expected in files.items())
        return
    if instance:
        assert not plan["canCopy"] and plan["canInstance"] and plan["extraBindings"] == 6
        click("fresh")
    else:
        assert plan["canCopy"]
    enter("id", "lin")
    enter("copy.name", "岚")
    click("apply")
    assert contents() == before
    enter("id", "lan")
    if instance:
        enter("tint", "invalid")
        click("apply")
        assert contents() == before
        enter("tint", "#a2bdff")
        shot("cast-instance")
    else:
        for source, dest in MAPPING.items():
            click("map." + source)
            click("map." + source + "." + dest)
        shot("cast-mapping")
    submit()
    copied = contents()
    assert copied[1] == before[1]
    cast = read(main)["value"]["cast"]
    original, replica = cast["lin"], cast["lan"]
    mapping = dict(zip(original["layers"], replica["layers"], strict=True))
    assert replica["name"] == "岚" and len(set(mapping.values())) == 3
    assert original == initial_book["cast"]["lin"]
    if instance:
        assert not set(mapping).intersection(mapping.values())
        items = initial_art["items"]
        items.extend([dict(item, id=mapping[item["id"]], color="#a2bdff") for item in items if item["id"] in mapping])
        assert read(scene) == initial_art
        for rows in initial_book["presets"].values():
            rows.extend([[row[0], mapping[row[1]], *row[2:]] for row in rows
                         if row[0] in ("motion", "deform") and row[1] in mapping])
        assert initial_book["presets"] == read(main)["value"]["presets"]
        proof["mapping"] = mapping
    else:
        assert mapping == MAPPING
    assert replica["mouth"] == original["mouth"] and replica["blink"] == original["blink"]
    for key, face in original["expressions"].items():
        assert replica["expressions"][key] == {mapping[k]: v for k, v in face.items()}
    assert not host.edit("story.cast.plan", source="lin")["canCopy"]
    history("undo", before)
    if instance:
        shot("cast-reverted")
        assert host.edit("story.cast.plan", source="lin") == plan
    history("redo", copied)
    initial = line()
    select("lan")
    click("replace")
    shot("cast-replace")
    submit()
    assert line() == dict(initial, speakerActor="lan", actors=[dict(initial["actors"][0], actor="lan")])
    history("undo", copied)
    shot("cast-alone")
    select("lan")
    expression("quiet")
    enter("x", 424)
    shot("cast-placing")
    submit()
    duo = contents()
    expected = initial["actors"] + [{"actor": "lan", "expression": "quiet", "offset": [424, 0]}]
    assert line() == dict(initial, actors=expected), line()
    history("undo", copied)
    history("redo", duo)
    select("lan")
    expression("soft")
    shot("cast-face")
    submit()
    expected[1]["expression"] = "soft"
    assert line() == dict(initial, actors=expected)
    final = contents()
    select("lan")
    click("remove")
    submit()
    assert line() == initial
    history("undo", final)
    history("undo", duo)
    history("redo", final)
    changed = {main, chapter, scene} if instance else {main, chapter}
    assert all(digest(p) == expected for p, expected in files.items() if p not in changed)
    assert scene.read_bytes() == copied[2]
    assert host.edit("workbench.sequence")["node"] == "call"
    show_story_and_scene(host)
    proof["viewport"] = host.workspace()["image"]
    shot("cast-pair")
    assert host.edit("story.check")["errors"] == 0
    proof.update(main=digest(main), sheet=digest(chapter), scene=digest(scene), actors=expected,
                 protected=len(files)-len(changed), revision=read(main)["value"]["revision"], copy=replica)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--stock", action="store_true")
    modes.add_argument("--instance", action="store_true", help="Create the sprites through the native UI")
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    editor = args.editor.resolve(strict=True)
    source = args.source.resolve(strict=True)
    output = args.output.resolve()
    assert not output.exists() and not output.is_relative_to(source)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    home = output/"双人创作"
    shutil.copytree(source, home, ignore=shutil.ignore_patterns(".azure", "__pycache__", "Translations", "*.azmeta"))
    if not args.stock and not args.instance:
        reserve_sprites(home/"assets/lookout.azure2d")
    seed_pipeline_cache(home, args.pipeline_cache)
    proof = dict(editor=digest(editor), actions=[], pictures={}, passed=False, physicalInput=False)
    try:
        with GraphHost(editor, home/"project.azureproject", output, startup_timeout=65) as host:
            try:
                exercise(host, home, proof, args.stock, args.instance)
            except Exception:
                if host.process.poll() is None:
                    screenshot(host, "cast-failure")
                raise
        if args.instance:
            with GraphHost(editor, home/"project.azureproject", output/"reopened", startup_timeout=65) as host:
                open_panel(host, "story-writing", "story.graph.search")
                fill(host, "story.graph.search", "call")
                assert host.edit("workbench.sequence")["node"] == "call"
                doc = host.edit("story.describe")["document"]
                assert doc["cast"]["lan"] == proof["copy"]
                assert next(n for n in doc["nodes"] if n["id"] == "call")["actors"] == proof["actors"]
                assert host.edit("story.check")["errors"] == 0
                for key, file in (("main", "story.azluadata"), ("sheet", "chapters/night.azluadata"),
                                  ("scene", "lookout.azure2d")):
                    assert digest(home/"assets"/file) == proof[key]
                show_story_and_scene(host)
                image = screenshot(host, "cast-reopened")
                shutil.copyfile(image, output/image.name)
                proof["pictures"]["cast-reopened"] = digest(image)
                proof["reopened"] = host.workspace()["image"]
        proof["passed"] = True
    finally:
        write(output/"cast.json", proof)
    print("PASS", len(proof["actions"]), len(proof["pictures"]), proof.get("revision"))


if __name__ == "__main__":
    main()
