"""Exercise declarative command authoring through the shipping editor."""
import argparse
import json
from pathlib import Path
import uuid

from editor_test_host import EditorHost
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest, fill, screenshot
from test_story_source_reload import wait_source


def replay(host, project, receipt):
    graph = project / "assets/graph.azluadata"
    schema = project / "assets/commands.azluadata"
    prefix = "commands-" + uuid.uuid4().hex[:8]

    def read():
        return json.loads(graph.read_bytes())["value"]

    def click(target):
        assert target in host.workspace()["widgets"], target
        host.click(target)
        receipt["clicks"].append(target)
        assert not host.workspace()["uiErrors"], host.workspace()["uiErrors"]

    def shot(label):
        previous = host.query("engine.screenshots")
        file = screenshot(host, prefix + "-" + label)
        assert host.query("engine.screenshots") == previous + 1
        receipt["captures"][label] = {"image": file.name, "sha256": digest(file)}

    def history(command):
        click("menu.Edit")
        click("menu." + command)

    def add(name):
        click("story.command.add")
        click("story.command.create." + name)
        selected = host.edit("workbench.sequence")["node"]
        value = next(row for row in read()["nodes"] if row["id"] == selected)
        assert value["command"]["type"] == name
        return selected

    def replace(doc):
        candidate = schema.with_suffix(".tmp")
        candidate.write_text(json.dumps(doc, ensure_ascii=False, indent=2), encoding="utf-8")
        candidate.replace(schema)

    click("tab.story-writing")
    click("story.workspace.expand")
    start = host.edit("story.source.status")
    assert start["bound"] and start["watching"], start
    declaration = json.loads(schema.read_bytes())
    commands = declaration["value"]["commands"]
    extra = dict(next(row for row in commands if row["id"] == "GiveItem"))
    extra.update(id="TestOnly", title="Dynamic", handler="project.extra", category="Custom", color="#cb87ff")
    commands.append(extra)
    replace(declaration)
    mounted = wait_source(host, lambda row: row["generation"] > start["generation"])
    assert host.edit("story.command.list") == declaration["value"]
    assert not mounted["diagnostic"], mounted
    # Introduce an invalid duplicate while the workspace is open.
    commands.append(extra)
    replace(declaration)
    rejected = wait_source(host, lambda row: row["rejected"] > mounted["rejected"])
    assert rejected["diagnostic"] and rejected["generation"] == mounted["generation"]
    assert host.edit("story.check")["errors"] > 0
    commands.pop()
    replace(declaration)
    wait_source(host, lambda row: not row["diagnostic"])
    original = graph.read_bytes()
    click("story.command.add")
    shot("catalog")
    click("story.command.create.TestOnly")
    assert read()["nodes"][1]["command"]["type"] == "TestOnly"
    history("Undo")
    assert graph.read_bytes() == original
    item = add("GiveItem")
    inserted = graph.read_bytes()
    click("story.command.param.item")
    click("story.command.param.item.1")
    click("story.command.param.silent")
    click("story.command.apply")
    changed = graph.read_bytes()
    assert read()["nodes"][1]["command"]["params"] == {"item": "key", "amount": 1, "silent": True}
    shot("inspector")
    history("Undo")
    assert graph.read_bytes() == inserted
    history("Redo")
    assert graph.read_bytes() == changed
    mini = add("PlayMinigame")
    click("story.command.output.leave")
    click("story.command.target.leave." + mini + ".retry")
    assert read()["nodes"][2]["command"]["routes"]["leave"] == {"next": mini, "input": "retry"}
    shot("branches")
    fill(host, "story.graph.search", "start")
    assert host.edit("workbench.sequence")["node"] == "start"
    click("story.mode.timeline")
    lane = "story.timeline.cue:ModifyStat"
    click(lane + ".add")
    before = graph.read_bytes()
    assert read()["nodes"][0]["cues"][0]["type"] == "ModifyStat"
    widgets = host.workspace()["widgets"]
    width = widgets[lane + ".lane"][2]
    # The key follows the pointer. Use the stationary lane centre for both
    # drag and release so the latter does not add a second displacement.
    for part, delta, down in ((".0", 0, False), (".0", 0, True),
                              (".lane", -width * .1, True), (".lane", -width * .1, False)):
        host.call("input", event=dict(action="mouse", target=lane + part, down=down, offset=[delta, 0]))
        host.frames(3)
        if down:
            assert graph.read_bytes() == before
            if part == ".lane":
                receipt["dragTime"] = host.workspace()["storyTimeline"]["seconds"]
                assert abs(receipt["dragTime"] - .4) < .012, receipt
    moved = graph.read_bytes()
    at = read()["nodes"][0]["cues"][0]["time"]
    assert abs(at - .4) < .012 and at == receipt["dragTime"], (at, receipt)
    shot("timeline")
    history("Undo")
    assert graph.read_bytes() == before
    history("Redo")
    assert graph.read_bytes() == moved
    click("story.workspace.expand")
    assert host.workspace()["panels"]["story-writing"]["docked"]
    report = host.edit("story.check")
    assert not report["errors"] and report["reachable"] == len(read()["nodes"]), report
    receipt.update(item=item, activity=mini, time=at, digest=digest(graph), nodes=report["reachable"],
                   catalog=digest(schema), rejected=rejected["diagnostic"])
    return read()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parents[1] / "examples/narrative")
    parser.add_argument("--pipeline-cache", type=Path)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    file = copy_project(args.project.resolve(), out / "指令", ["narrative"], args.pipeline_cache)
    program = args.executable.resolve()
    receipt = {"clicks": [], "captures": {}, "binary": digest(program)}
    with EditorHost(program, file, out / "edit", startup_timeout=75) as host:
        book = replay(host, file.parent, receipt)
    with EditorHost(program, file, out / "reopen", startup_timeout=50) as host:
        assert host.edit("story.describe")["document"] == book
        assert host.edit("story.check")["errors"] == 0
    assert digest(program) == receipt["binary"]
    (out / "commands.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2), encoding="utf-8")
    print("Verified schema replacement, graph, forms, cue drag, history and reopen", out)


if __name__ == "__main__":
    main()
