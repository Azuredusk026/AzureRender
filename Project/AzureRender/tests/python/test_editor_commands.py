"""Exercise declarative command authoring through the shipping editor."""
import engine_paths
import argparse
import json
from pathlib import Path
import time
import uuid

from PIL import Image
from editor_test_host import EditorHost
from narrative_playback import EditorPlayback
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest, fill, screenshot
from test_story_source_reload import changed_pixels, wait_source


def lower_ports(file, bounds, color):
    """Locate the paired bottom pins by schema colour inside the graph only."""
    x, y, width, height = map(round, bounds)
    rgb = tuple(bytes.fromhex(color.removeprefix("#")))
    with Image.open(file) as shot:
        pixels = shot.crop((x, y, x + width, y + height)).convert("RGB")
    data = pixels.load()
    ink = [(u, v) for v in range(height) for u in range(width) if data[u, v] == rgb]
    assert ink, (color, bounds)
    # The filled output and hollow input share a row. Use the height of
    # the filled dot to estimate the centre at the current viewport scale.
    right = max(u for u, _ in ink)
    bottom = max(v for u, v in ink if u >= right - 3)
    rows = {v for u, v in ink if u >= right - 3}
    top = bottom
    while top - 1 in rows:
        top -= 1
    left = min(u for u, v in ink if top <= v <= bottom)
    radius = (bottom - top) / 2
    assert radius >= 2 and right - left > 8 * radius
    row = (top + bottom - height) / 2
    return [[right - radius - width / 2, row], [left + radius - width / 2, row]]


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
        return file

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
    extra.update(id="TestOnly", title="Dynamic", category="Custom", color="#cb87ff")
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
    before_wire = graph.read_bytes()
    color = next(row["color"] for row in commands if row["id"] == "PlayMinigame")
    pins = lower_ports(shot("ports"), host.workspace()["widgets"]["story.graph"], color)
    for offset, down in ((pins[0], False), (pins[0], True), (pins[1], True), (pins[1], False)):
        host.call("input", event=dict(action="mouse", target="story.graph", offset=offset, down=down))
        host.frames(3)
        if down:
            assert graph.read_bytes() == before_wire
    assert read()["nodes"][2]["command"]["routes"]["leave"] == {"next": mini, "input": "retry"}
    receipt["pinDrag"] = pins
    wired = graph.read_bytes()
    history("Undo")
    assert graph.read_bytes() == before_wire
    click("story.command.output.leave")
    click("story.command.target.leave." + mini + ".retry")
    assert read()["nodes"][2]["command"]["routes"]["leave"] == {"next": mini, "input": "retry"}
    assert graph.read_bytes() == wired
    shot("branches")
    fill(host, "story.graph.search", "start")
    assert host.edit("workbench.sequence")["node"] == "start"
    # One port registry serves dialogue links, choices and command outputs.
    before_routes = graph.read_bytes()
    click("story.next")
    click("story.next." + mini + ".retry")
    start = read()["nodes"][0]
    assert start["next"] == mini and start["input"] == "retry", start
    history("Undo")
    assert graph.read_bytes() == before_routes

    click("story.choice.open")
    fill(host, "story.choice.text", "Retry")
    click("story.choice.target")
    click("story.choice.target.node." + mini)
    click("story.choice.target.input")
    shot("choice-ports")
    click("story.choice.target.input.retry")
    click("story.choice.apply")
    with_port = graph.read_bytes()
    choice = read()["nodes"][0]["choices"][0]
    assert choice["next"] == mini and choice["input"] == "retry", choice
    click("story.choice.open")
    click("story.choice.target")
    click("story.choice.target.node.end")
    click("story.choice.apply")
    changed_choice = read()["nodes"][0]["choices"][0]
    assert changed_choice["next"] == "end" and "input" not in changed_choice, changed_choice
    history("Undo")
    assert graph.read_bytes() == with_port
    history("Undo")
    assert graph.read_bytes() == before_routes
    receipt["routes"] = {"line": start["input"], "choice": choice, "replaced": changed_choice}
    # Grow a second page by changing only the project's catalog.
    generation = host.edit("story.source.status")["generation"]
    stat = next(row for row in commands if row["id"] == "ModifyStat")
    commands.extend(dict(stat, id="Alt" + str(i), title="Track " + str(i)) for i in range(6))
    replace(declaration)
    wait_source(host, lambda row: row["generation"] > generation)
    assert host.edit("story.command.list") == declaration["value"]
    assert graph.read_bytes() == before_routes
    fill(host, "story.graph.search", "start")
    click("story.mode.timeline")
    lane = "story.timeline.cue:ModifyStat"
    first = host.workspace()["widgets"]
    assert all("story.timeline.cue:Alt" + str(i) + ".add" in first for i in range(6))
    assert lane + ".add" not in first
    click("story.timeline.page")
    click("story.timeline.page.1")
    assert host.workspace()["storyTimeline"]["page"] == 1
    assert "story.timeline.cue:Alt0.add" not in host.workspace()["widgets"]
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
    # A selected diamond keeps its key time while the playhead moves.
    host.edit("workbench.sequence.seek", node="start", seconds=.75)
    host.frames(3)
    cursor = host.workspace()["storyTimeline"]
    assert cursor["seconds"] == .75 and cursor["selectedSeconds"] == at, cursor
    shot("timeline")
    history("Undo")
    assert graph.read_bytes() == moved
    history("Undo")
    assert graph.read_bytes() == before
    history("Redo")
    assert graph.read_bytes() == moved
    click(lane + ".0")
    click("story.timeline.edit")
    fill(host, "story.timeline.property.delta", "101")
    click("story.timeline.apply")
    assert graph.read_bytes() == moved and "story.timeline.cancel" in host.workspace()["widgets"]
    fill(host, "story.timeline.property.delta", "2.5")
    click("story.timeline.apply")
    key = read()["nodes"][0]["cues"][0]
    assert key["params"]["delta"] == 2.5 and key["time"] == at, key
    history("Undo")
    assert graph.read_bytes() == moved

    # A concurrent editor transaction invalidates the outstanding edit.
    click(lane + ".0")
    click("story.timeline.edit")
    old = read()["nodes"][0]["cues"][0]
    host.edit("story.timeline.key", action="move", node="start", lane="cue:ModifyStat",
              index=0, time=.6, expected=old)
    host.frames(3)
    popup = host.workspace()["widgets"]
    assert "story.timeline.conflict" in popup and "story.timeline.apply" not in popup, popup.keys()
    shot("conflict")
    click("story.timeline.cancel")
    assert read()["nodes"][0]["cues"][0] == dict(old, time=.6)
    history("Undo")
    assert graph.read_bytes() == moved
    receipt["timelineEdit"] = dict(page=1, rejected=101, accepted=key["params"]["delta"], conflict=True,
                                   cursor=cursor["seconds"], selected=cursor["selectedSeconds"])
    click("story.mode.writing")
    click("story.workspace.expand")
    assert host.workspace()["panels"]["story-writing"]["docked"]
    report = host.edit("story.check")
    assert not report["errors"] and report["reachable"] == len(read()["nodes"]), report
    receipt.update(item=item, activity=mini, time=at, digest=digest(graph), nodes=report["reachable"],
                   catalog=digest(schema), rejected=rejected["diagnostic"])
    # Play exactly the graph saved via the inspector. GiveItem applies once,
    # the timed stat cue is drained once, and retry enters a fresh suspension.
    player = EditorPlayback(host, "assets:/stage.azurelevel", receipt)
    player.expect("start", False, at_seconds=at, key=0, score=1.5, points=0)
    player.expect(mini, True, "vn-next", key=1, score=1.5, notice="")
    player.expect(mini, True, "board-hit", key=1, points=0)
    player.expect(mini, True, "board-leave", key=1, points=0)
    before = shot("retry")
    player.expect(mini, True, "board-hit", key=1, points=0)
    player.expect("end", False, "board-hit", key=1, score=1.5, points=2)
    after = shot("win")
    steps = receipt["play"]
    rect = steps[-1]["image"]
    assert steps[-3]["image"] == rect and all(s["pointer"] for s in steps if s["action"]), steps
    x, y, w, h = map(round, rect)
    area = x + 5, y + 5, x + w - 5, y + h - 5
    with Image.open(before) as retry, Image.open(after) as won:
        changed = changed_pixels(retry.crop(area).convert("RGB"), won.crop(area).convert("RGB"))
    assert changed > 1024, ("Retry and win look identical inside the viewport", area, changed)
    receipt.update(gameView={"bounds": area, "changed": changed})
    player.stop()
    assert graph.read_bytes() == moved
    return read()


def legacy(host, file, receipt):
    # Mount the unmodified Story v2 director in the same process after a
    # neutral graph. Its local state and legacy projection must stay separate.
    host.edit("project.open", path=str(file))
    host.frames(12)
    host.click("tab.story-writing")
    report = host.edit("story.check")
    assert report["errors"] == 0 and report["reachable"] == 2, report
    assert not host.edit("story.command.list")["commands"]
    assert "story.mode.layout" in host.workspace()["widgets"]
    graph = file.parent / "assets/legacy.azluadata"
    before = graph.read_bytes()
    host.click("story.workspace.expand")
    fill(host, "story.graph.search", "start")
    fill(host, "story.dialogue", "Hi")
    assert json.loads(graph.read_bytes())["value"]["nodes"][0]["text"] == "Hi"
    host.click("menu.Edit")
    host.click("menu.Undo")
    assert graph.read_bytes() == before
    host.click("story.workspace.expand")
    proof = receipt["legacy"] = {"graph": digest(graph)}
    # A project may reopen with the viewport closed. Play must reveal
    # the live image, then give back the author's hidden panel on Stop.
    assert host.workspace()["panels"]["viewport"]["open"]
    host.click("menu.View")
    host.click("panel.viewport")
    assert not host.workspace()["panels"]["viewport"]["open"]
    player = EditorPlayback(host, "assets:/legacy.azurelevel", proof)
    player.expect("start", False, frames=25, visits=0)
    player.expect("start", False, "vn-save", visits=0)
    player.expect("end", False, "vn-next", visits=1)
    player.expect("start", False, "vn-load", visits=0)
    file = screenshot(host, "legacy-" + uuid.uuid4().hex[:8] + "-restored")
    proof.update(image=file.name, sha256=digest(file))
    player.stop()
    assert not host.workspace()["panels"]["viewport"]["open"]
    proof["restoredHiddenViewport"] = True
    assert graph.read_bytes() == before


def create_from_template(host, output, source, receipt):
    """Go from a project with no editor plugins to a fresh copy via Project Center."""
    assert not host.workspace()["plugins"]
    assert "narrative" in {row["id"] for row in host.edit("project.templates")}
    host.click("menu.File")
    host.click("menu.Projects")
    if "project.name" not in host.workspace()["widgets"]:
        host.click("tab.projects")
    host.click("project.template.narrative")
    fill(host, "project.name", "交互工程")
    fill(host, "project.create.path", output)
    shot = screenshot(host, "commands-" + uuid.uuid4().hex[:8] + "-template")
    receipt["captures"]["template"] = {"image": shot.name, "sha256": digest(shot)}
    host.click("project.create")
    target = output / "交互工程/project.azureproject"
    until = time.monotonic() + 30
    while Path(host.workspace()["project"]["path"]) != target:
        assert time.monotonic() < until, host.workspace()["feedback"]
        host.frames(4)
    host.frames(8)
    assert host.workspace()["plugins"] == ["narrative"]
    original = json.loads((source / "project.azureproject").read_bytes())
    created = json.loads(target.read_bytes())
    assert created["id"] != original["id"] and created["name"] == "交互工程"
    for key in ("startupScene", "plugins", "runtime"):
        assert created[key] == original[key]
    assert not (target.parent / "shop.azureproject").exists()
    assert digest(target.parent / "GAME-GUIDE.md") == digest(source / "GAME-GUIDE.md")
    for path in ("assets/commands.azluadata", "assets/board.lua", "assets/graph.azluadata"):
        assert digest(target.parent / path) == digest(source / path)
    receipt["template"] = {"source": original["id"], "created": created["id"], "plugins": created["plugins"]}
    return target


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=engine_paths.ROOT / "examples/narrative")
    parser.add_argument("--pipeline-cache", type=Path)
    parser.add_argument("--from-template", action="store_true", help="Create a new project in Project Center")
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    selected = [] if args.from_template else ["narrative"]
    file = copy_project(args.project.resolve(), out / "指令", selected, args.pipeline_cache)
    other = copy_project(args.project.resolve(), out / "分层", ["narrative"], args.pipeline_cache)
    manifest = json.loads(other.read_bytes())
    manifest["startupScene"] = "assets:/legacy.azurelevel"
    other.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    program = args.executable.resolve()
    receipt = {"clicks": [], "captures": {}, "binary": digest(program)}
    with EditorHost(program, file, out / "edit", startup_timeout=75) as host:
        if args.from_template:
            file = create_from_template(host, out, args.project.resolve(), receipt)
        book = replay(host, file.parent, receipt)
    with EditorHost(program, file, out / "reopen", startup_timeout=50) as host:
        assert host.edit("story.describe")["document"] == book
        assert host.edit("story.check")["errors"] == 0
        legacy(host, other, receipt)
    assert digest(program) == receipt["binary"]
    (out / "commands.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2), encoding="utf-8")
    print("Verified schema replacement, graph, forms, cue drag, history, live handlers, reopen and legacy rollback", out)


if __name__ == "__main__":
    main()
