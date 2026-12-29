"""Select another authored clip in the inspector and verify its own sound cue."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import shutil

from editor_test_host import EditorHost
from test_editor_motion_cue import open_actor, playback
from project_data import digest, read, save


def animator(project):
    level = read(project.parent / "assets/echo.azurelevel")
    node = next(node for node in level["nodes"] if node["id"] == "pencil")
    return node["components"]["azure.animator"]["data"]


def run(engine, source, output):
    output.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    root = output / "小剧场"
    shutil.copytree(source.parent, root, ignore=shutil.ignore_patterns(".azure"))
    project = root / source.name
    assets = root / "assets"
    inputs = {name: digest(assets / name) for name in ("pencil.gltf", "pencil.json", "events/pencil.lua", "pencil.wav")}
    original = animator(project)
    assert original["state"] == "lift"
    clips = [clip["name"] for clip in read(assets / "pencil.gltf")["animations"]]
    assert clips == ["PencilLift", "PencilTap"]
    editor, player = engine / "bin/AzureRender.exe", engine / "bin/AzurePlayer.exe"
    history = []

    def preview(host, step, state, index):
        frame = 38 if state == "lift" else 12
        result = host.edit("animation.sample", node="pencil", time=frame/60)["pencil"]
        assert result["state"] == state and result["clip"] == index and abs(result["time"]-frame/60) < 1e-5
        history.append(dict(step=step, state=state, clip=clips[index], index=index, frame=frame))

    with EditorHost(editor, project, output / "choose") as host:
        open_actor(host)
        preview(host, "before", "lift", 0)
        host.edit("component.field", type="azure.animator", field="state", value="tap")
        preview(host, "select", "tap", 1)
        host.edit("history.undo")
        preview(host, "undo", "lift", 0)
        host.edit("history.redo")
        preview(host, "redo", "tap", 1)
        host.click("save")
        assert not host.workspace()["dirty"]
    assert animator(project) == dict(original, state="tap")
    with EditorHost(editor, project, output / "reopen") as host:
        open_actor(host)
        preview(host, "reopen", "tap", 1)
    assert all(digest(assets / name) == value for name, value in inputs.items())
    outcome = playback(player, project, output / "player", 12, 1)
    save(output / "summary.json", dict(sourceGroup="clickheroine_rest_morning_003", sourceRow=1738, motion=59,
         inputs=inputs, before=original, after=animator(project), history=history, visits=outcome,
         editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("install", "project", "output"):
        parser.add_argument("--" + name, required=True, type=Path)
    args = parser.parse_args()
    run(args.install.resolve(), args.project.resolve(), args.output.resolve())
