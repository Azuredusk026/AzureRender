"""Exercise project-scoped editor extensions through production UI and edit commands."""
import engine_paths
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import uuid

from editor_test_host import EditorHost
from studio_window_menu import open_plugin_panel
from test_editor_publish_receipt import screenshot, seed_pipeline_cache


def copy_project(source, directory, plugins=None, cache=None, *, entry="project.azureproject"):
    shutil.copytree(source, directory, ignore=shutil.ignore_patterns(".azure", "__pycache__"))
    file = directory / entry
    if plugins is not None:
        manifest = json.loads(file.read_bytes())
        manifest["plugins"] = plugins
        # Keep the project id to catch caches keyed only by id.
        file.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    seed_pipeline_cache(directory, cache)
    return file


def inspect(host, active):
    workspace = host.workspace()
    commands = {item["id"] for item in host.call("describe")["edits"]}
    aliases = {"cast-add", "cast-patch", "cast-delete", "variable-set", "variable-remove", "skin-patch"}
    modes = {"preview.mode", "preview.modes"}
    owned = sorted(key for key in commands if key.startswith(("story.", "workbench.sequence")) or key in aliases | modes)
    assert not workspace["uiErrors"], workspace["uiErrors"]
    assert host.edit("plugin.describe")["active"] == workspace["plugins"] == (["narrative"] if active else [])
    assert ("story-writing" in workspace["panels"]) == active
    assert ("storySource" in workspace) == active
    if active:
        assert workspace["panels"]["story-writing"]["docked"]
        assert aliases | modes <= commands, (aliases | modes) - commands
        assert host.edit("preview.modes") == dict(active="narrative", available=["narrative"])
        assert {"story.describe", "story.check", "story.node.patch", "workbench.sequence.seek"} <= set(owned)
        assert host.edit("story.describe")["bound"]
        status = host.workspace()["storySource"]
        assert status["bound"] and not status["diagnostic"]
        assert status["generation"] == host.edit("story.source.status")["generation"]
        check = host.edit("diagnostic.provider", id="narrative")
        assert check == host.edit("story.check") and check["errors"] == 0, check
        assert host.edit("workbench.sequence")["node"] == "start"
    else:
        assert not owned and "storyTimeline" not in workspace
        assert not any("story-writing" in key or key.startswith("story.") for key in workspace["widgets"])
    return dict(plugins=workspace["plugins"], commands=owned, panels=sorted(workspace["panels"]),
                allCommands=sorted(commands))


def bare(executable, project, output, cache):
    output.mkdir(parents=True, exist_ok=False)
    file = copy_project(project, output / "空目录", [], cache)
    manifest = json.loads(file.read_bytes())
    manifest["runtime"]["systems"] = []
    file.write_text(json.dumps(manifest, ensure_ascii=False, indent=2), encoding="utf-8")
    with EditorHost(executable, file, output, startup_timeout=80) as host:
        receipt = inspect(host, False)
        shot = screenshot(host, "bare-" + uuid.uuid4().hex[:8])
        receipt.update(capture=shot.name, sha256=hashlib.sha256(shot.read_bytes()).hexdigest(),
                       binary=hashlib.sha256(executable.read_bytes()).hexdigest())
        original = host.workspace()
        missing = copy_project(project, output / "无工厂", ["narrative"], cache)
        # Isolate the editor factory from runtime-system availability in a bare build.
        candidate = dict(manifest, plugins=["narrative"])
        missing.write_text(json.dumps(candidate, ensure_ascii=False, indent=2), encoding="utf-8")
        assert "narrative" not in {entry["id"] for entry in host.edit("package.list")["packages"]}
        # Opening schedules a candidate. Registration is checked when the
        # session tries to activate it on a subsequent frame.
        scheduled = host.edit("project.open", path=str(missing))
        assert scheduled["pending"] and scheduled["project"] == original["project"]["id"], scheduled
        host.frames()
        after = host.workspace()
        failure, = [entry for entry in after["feedback"] if entry["source"] == "project.open"
                    and entry not in original["feedback"]]
        assert failure["severity"] == "error" and failure["message"] in {
            "Unavailable editor plugin: narrative",
            "Unable to load the project. Check the project files and permissions. See the startup log for details.",
        }, failure
        for key in ("document", "project", "documentGuard", "plugins"):
            assert after[key] == original[key], (key, original[key], after[key])
        assert inspect(host, False)["allCommands"] == receipt["allCommands"]
        # The shell can localise its error. Reopen the exact same project without
        # the missing factory to prove the declaration caused the rejection.
        assert json.loads(missing.read_bytes()) == candidate
        missing.write_bytes(file.read_bytes())
        host.edit("project.open", path=str(missing))
        host.frames(10)
        opened = host.workspace()
        assert Path(opened["project"]["path"]).samefile(missing), opened["project"]
        assert inspect(host, False)["allCommands"] == receipt["allCommands"]
        receipt.update(unavailable=failure, retained=after["document"], reopened=opened["project"]["path"])
    (output / "bare.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print("Empty application catalogs, editor startup and missing factory rollback verified", output)


def exercise(executable, project, output, cache):
    output.mkdir(parents=True, exist_ok=False)
    disabled = copy_project(project, output / "原生", [{"id": "narrative", "enabled": False}], cache)
    enabled = copy_project(project, output / "编排", ["narrative"], cache)
    receipt = {}
    label = "plugins-" + uuid.uuid4().hex[:8]
    with EditorHost(executable, disabled, output, startup_timeout=80) as host:
        for name, file, expected in (("off", None, False), ("on", enabled, True),
                                     ("unloaded", disabled, False), ("remounted", enabled, True)):
            if file:
                host.edit("project.open", path=str(file))
                host.frames(10)
            if expected and not host.workspace()["panels"]["story-writing"]["open"]:
                open_plugin_panel(host, "story-writing")
                host.frames()
            receipt[name] = inspect(host, expected)
            if expected:
                if "story.mode.timeline" not in host.workspace()["widgets"]:
                    host.click("tab.story-writing")
                host.click("story.mode.timeline")
                host.frames()
                assert host.workspace()["storyTimeline"]["node"] == "start"
            if name != "remounted":
                shot = screenshot(host, label + "-" + name)
                receipt[name]["capture"] = shot.name
                receipt[name]["sha256"] = hashlib.sha256(shot.read_bytes()).hexdigest()
            if expected:
                host.edit("workbench.sequence.seek", node="end", seconds=0.5)
                host.frames()
                assert host.edit("workbench.sequence")["node"] == "end"
        base = set(receipt["off"]["allCommands"])
        assert set(receipt["on"]["allCommands"]) == base | set(receipt["on"]["commands"])
        assert receipt["on"]["allCommands"] == receipt["remounted"]["allCommands"]
        assert receipt["off"]["allCommands"] == receipt["unloaded"]["allCommands"]
        assert receipt["off"]["panels"] == receipt["unloaded"]["panels"]

        # Switch two live sources on a bound story. Neither transport may
        # reset the other's cursor or detach its authoring commands.
        host.edit("package.set", id="vfx-editor", enabled=True)
        host.frames(10)
        assert host.edit("preview.modes") == dict(active="narrative", available=["narrative", "vfx-editor"])
        host.edit("vfx.create", id="spark")
        host.frames(10)
        host.edit("vfx.preview", action="seek", seconds=.625)
        assert host.edit("preview.modes")["active"] == "vfx-editor"
        host.edit("preview.mode", id="narrative")
        host.edit("workbench.sequence.seek", node="end", seconds=.5)
        host.frames()
        assert host.edit("workbench.sequence")["node"] == "end"
        host.edit("preview.mode", id="vfx-editor")
        host.frames()
        assert host.edit("vfx.describe")["seconds"] == .625
        assert host.edit("workbench.sequence")["node"] == "end"
        assert not host.workspace()["uiErrors"]
        receipt["coexistence"] = host.edit("preview.modes")
    (output / "plugins.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print("Project switch verified", len(receipt["on"]["commands"]), "commands", output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=engine_paths.ROOT / "examples/narrative")
    parser.add_argument("--pipeline-cache", type=Path)
    parser.add_argument("--bare", action="store_true", help="Verify an executable linked with empty catalogs")
    args = parser.parse_args()
    test = bare if args.bare else exercise
    test(args.executable.resolve(), args.project.resolve(), args.output.resolve(), args.pipeline_cache)
