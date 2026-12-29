"""Move a bound ambient stream with editor content history and replay its route."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import os
from pathlib import Path
import shutil

from editor_test_host import EditorHost
from test_editor_story_ambient import round_trip, saved_binding, select_source
from test_editor_story_choice import digest, save


def run(engine, source, root):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    folder = root / "小剧场"
    shutil.copytree(source.parent, folder, ignore=shutil.ignore_patterns(".azure"))
    project = folder / source.name
    assets = folder / "assets"
    original = assets / "replacement.aac"
    moved = assets / "环境声/回顾.aac"
    moved.parent.mkdir()
    binding = saved_binding(project)
    identity = binding["asset"]
    audio_hash = digest(original)
    editor = engine / "bin/AzureRender.exe"
    player = engine / "bin/AzurePlayer.exe"
    history = []

    def check(host, present, absent, step):
        ref = "assets:/" + present.relative_to(assets).as_posix()
        record = host.edit("asset.inspect", asset=identity)
        assert record["path"] == ref and record["id"] == identity, record
        assert digest(present) == audio_hash and saved_binding(project) == binding
        assert not absent.exists() and not Path(str(absent) + ".azmeta").exists()
        assert Path(str(present) + ".azmeta").is_file()
        history.append(dict(step=step, path=ref, id=record["id"], sha256=audio_hash))

    with EditorHost(editor, project, root / "move") as host:
        check(host, original, moved, "before")
        plan = host.edit("asset.move", asset=identity, destination="assets:/环境声/回顾.aac", dryRun=True)
        assert original.is_file() and not moved.exists()
        host.edit("asset.move", planId=plan["id"])
        check(host, moved, original, "move")
        host.edit("content.undo")
        check(host, original, moved, "undo")
        host.edit("content.redo")
        check(host, moved, original, "redo")
    with EditorHost(editor, project, root / "reopen") as host:
        select_source(host)
        check(host, moved, original, "reopen")
        assert not host.workspace()["dirty"]
    route = round_trip(player, project, root / "player", [assets / "original.aac", moved], moved)
    assert [entry["audioStarts"] for entry in route] == [0, 1, 1, 2]
    log = (root / "player/player.log").read_text(encoding="utf-8")
    streams = [line.split("Streaming source: ", 1)[1] for line in log.splitlines() if "Streaming source: " in line]
    assert [Path(path) for path in streams] == [moved, moved], streams
    save(root / "summary.json", dict(binding=binding, history=history, affected=plan["affected"],
         route=route, editorSha256=digest(editor), playerSha256=digest(player)))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("install", "project", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    run(args.install.resolve(), args.project.resolve(), args.output.resolve())
