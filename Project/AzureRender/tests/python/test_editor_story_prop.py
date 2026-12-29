"""Verify a scene-specific prop survives authoring and appears only on its route."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import shutil

from editor_test_host import EditorHost
from test_editor_story_choice import digest, play, save


def run(engine, source, output):
    output.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    project = output / "小剧场"
    shutil.copytree(source.parent, project, ignore=shutil.ignore_patterns(".azure"))
    config = project / "project.azureproject"
    scene = project / "assets/echo.azurelevel"
    menu = project / "assets/menu.azurelevel"
    unchanged = digest(menu)
    editor = engine / "bin/AzureRender.exe"
    node = "story-book"
    position = [0.6, 0.4, -1.2]
    with EditorHost(editor, config, output / "arrange") as host:
        host.edit("document.open", path="assets:/echo.azurelevel")
        host.frames()
        host.edit("node.create-preset", preset="cube", id=node)
        host.edit("node.rename", value="回顾桌上的书")
        host.edit("component.field", type="azure.transform", field="translation", value=position)
        host.edit("component.field", type="azure.transform", field="scale", value=[0.45, 0.08, 0.32])
        host.click("save")
        assert not host.workspace()["dirty"]
    saved = digest(scene)
    with EditorHost(editor, config, output / "reopen") as host:
        host.edit("document.open", path="assets:/echo.azurelevel")
        host.frames()
        host.edit("node.select", id=node)
        assert host.workspace()["selectedName"] == "回顾桌上的书"
    assert digest(menu) == unchanged and digest(scene) == saved
    outcomes = {}
    routes = [
        ("temporary", [(6,49)], "echo", 2, True),
        ("restored", [(6,49),(16,82)], "menu", 3, False),
        ("replayed", [(6,49),(16,82),(26,49)], "echo", 4, True),
    ]
    for name, keys, scene_id, revision, expected in routes:
        result = play(engine, config, output / name, keys, scene_id, revision)
        props = [n for n in result["nodes"] if n["id"] == node]
        assert len(props) == int(expected)
        if props:
            assert props[0]["visible"]
            assert all(abs(a-b)<1e-4 for a,b in zip(props[0]["translation"],position))
        outcomes[name] = dict(scene=scene_id, revision=revision, prop=props[0] if props else None)
    save(output / "summary.json", dict(savedScene=saved, originalMenu=unchanged,
         editorSha256=digest(editor), playerSha256=digest(engine/"bin/AzurePlayer.exe"), outcomes=outcomes))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    run(args.install.resolve(), args.project.resolve(), args.output.resolve())
