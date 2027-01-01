"""Replay Story Graph on an empty 3D project with the shipped Narrative plugin."""
import argparse
import json
import math
from pathlib import Path
import shutil
import tempfile
import time

import engine_paths
from graph_input import Canvas, GraphHost, open_panel
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest, fill, screenshot


def wait(host, condition, timeout=7):
    end = time.monotonic() + timeout
    while True:
        state = host.workspace()
        assert not state["uiErrors"], state["uiErrors"]
        if condition(state):
            return state
        if time.monotonic() > end:
            raise AssertionError((state.get("storySource"), state.get("storyPlayback"),
                                  [k for k in state["widgets"] if k.startswith(("story.", "asset.", "component."))][:80]))
        host.frames(4)


def capture(host, report, name):
    path = screenshot(host, "director-" + name, keep_pointer=True)
    report["captures"][name] = dict(image=path.name, sha256=digest(path))


def binding(host, assets, report):
    open_panel(host, "story-writing", "story.asset.empty")
    state = host.workspace()
    assert not state["storySource"]["bound"] and state["nodeCount"] == 0
    assert state["panels"]["story-writing"]["title"].startswith("Story Graph")
    capture(host, report, "empty")
    # The shared card centres the pair of CTA buttons below the description.
    host.click("story.asset.empty", offset=[-65, 17])
    state = wait(host, lambda s: "story.asset.binding" in s["widgets"])
    assert state["nodeCount"] == 1 and state["storySource"]["bound"]
    assert "story.graph.hint" in state["widgets"], "A new graph should explain how to add its next node"
    first = host.edit("story.describe")
    file = Path(first["path"])
    book = json.loads(file.read_bytes())["value"]
    assert book == first["document"] and book["storyVersion"] == 2
    assert file.parent == assets and book["chapters"][0]["scenes"][0]["nodes"] == [book["start"]]
    assert first["director"] and first["asset"] and not first["dirty"]
    capture(host, report, "bound")
    report["director"] = first["director"]
    report["asset"] = first["asset"]
    host.click("save")
    host.click("hierarchy.empty")
    assert not host.workspace()["selection"]
    bar = host.workspace()["widgets"]["story.asset.binding"]
    host.click("story.asset.binding", offset=[bar[2] * .18, 0])
    wait(host, lambda s: s["activeSelection"] == first["director"])
    report["boundSelection"] = True
    # Create an independent second file using Assets > Create, then explicitly
    # switch to the director before double-clicking the Project row.
    host.edit("workspace.panel", id="story-writing", visible=False)
    host.frames()
    assert not host.workspace()["panels"]["story-writing"]["open"]
    host.click("menu.Assets")
    host.click("menu.assets.new")
    host.click("asset.new.story")
    other, = (p for p in assets.glob("*.story.azluadata") if p != file)
    second = json.loads(other.with_name(other.name + ".azmeta").read_bytes())["id"]
    row = "asset." + second
    wait(host, lambda s: row in s["widgets"] and s["contentNavigation"]["selected"] == [second])
    state = wait(host, lambda s: "story.overflow" in s["widgets"] and s["storySource"]["asset"] == second)
    host.click("story.overflow")
    wait(host, lambda s: "story.asset.attach" in s["widgets"])
    Canvas(host, "story.graph", "story.graph").key("Escape")
    assert state["panels"]["story-writing"]["selected"] and host.edit("story.describe")["asset"] == second
    report["createFromAssets"] = True
    button = "component.open.azure.story-director"
    if button not in host.workspace()["widgets"]:
        host.click("tab.inspector")
    host.click(button)
    wait(host, lambda s: s["storySource"]["asset"] == first["asset"] and "story.graph" in s["widgets"])
    assert host.edit("story.describe")["director"] == first["director"]
    report["inspector"] = True
    host.click("tab.viewport")
    for _ in range(2):
        host.call("input", event=dict(action="click", target=row))
        host.frames(3)
    wait(host, lambda s: s["storySource"]["asset"] == second and "story.overflow" in s["widgets"])
    assert not host.edit("story.describe")["director"]
    report["doubleClick"] = second
    host.click("story.overflow")
    assert "story.asset.attach" in host.workspace()["widgets"]
    host.click("story.asset.open")
    host.click("story.asset.pick." + first["asset"])
    wait(host, lambda s: s["storySource"]["asset"] == first["asset"])
    # The binding control occupies the right half before Ping and Save.
    w = host.workspace()["widgets"]["story.asset.save"][2]
    host.click("story.asset.save", offset=[-w - 5, 0])
    wait(host, lambda s: s["contentNavigation"]["selected"] == [first["asset"]] and
         "asset." + first["asset"] in s["widgets"])
    report["ping"] = True
    return file


def create(host, canvas, report, kind, at, search=""):
    x, y, width, height = canvas.widgets()["story.graph"]
    offset = [(at[0] - .5) * width, (at[1] - .5) * height]
    host.click("story.graph", button="right", offset=offset)
    state = host.workspace()
    position = state["storyGraph"]["contextGraphPos"]
    anchor = canvas.point("background-context")
    assert math.dist(anchor, (x + width * at[0], y + height * at[1])) < 2, anchor
    if kind == "dialogue":
        capture(host, report, "create-menu")
    if search:
        canvas.event("text", text=search)
    # The entries child contains either the three rows or the filtered match.
    row_height = canvas.widgets()["story.graph.createMenu"][3]
    host.click("story.graph.createMenu", offset=[0, 0 if search else -row_height / 3])
    doc = host.edit("story.describe")
    current = host.workspace()["storyGraph"]["node"]
    assert current in doc["positions"] and math.dist(doc["positions"][current], position) < .02, (current, position, doc)
    assert doc["dirty"]
    index, = (n for n, row in enumerate(doc["document"]["nodes"], 1) if row["id"] == current)
    point = canvas.point("node." + str(index))
    # The shared canvas reports the header centre of a 238 x 46 logical header.
    # A new required output can introduce a pending-routes footer.
    nx, ny, nw, nh = canvas.widgets()["story.graph"]
    zoom = state["storyGraph"]["zoom"]
    expected = (anchor[0] + (nx - x) + (nw - width)/2 + 119 * zoom,
                anchor[1] + (ny - y) + (nh - height)/2 + 23 * zoom)
    assert math.dist(point, expected) < 2, (point, expected, anchor)
    report["created"][kind] = dict(node=current, position=position, click=anchor, header=point)
    return current, "story.graph.node." + str(index)


def toolbar(host, canvas, report):
    widgets = canvas.widgets()
    binding = widgets["story.asset.binding"]
    strip = widgets["story.toolbar"]
    assert 26 <= strip[1] - binding[1] <= 32 and 27 <= strip[3] <= 29, (binding, strip)
    row = ("story.mode.writing", "story.mode.timeline", "story.play-story", "story.play-options",
           "story.graph.search", "story.graph.fit", "story.overflow")
    previous = strip[0]
    for key in row:
        x, y, w, h = widgets[key]
        assert previous - 1 <= x and w > 0 and strip[1] <= y < y + h <= strip[1] + strip[3], (key, widgets[key], strip)
        previous = x + w
    assert abs(previous - strip[0] - strip[2]) <= 2
    assert 0 <= widgets["story.graph"][1] - strip[1] - strip[3] <= 10
    assert 0 <= widgets["story.node.add"][1] - strip[1] - strip[3] <= 10
    assert "story.command.add" not in widgets and "story.play-current" not in widgets
    fields = {}
    for label, key in (("speaker", "speaker"), ("dialogue", "dialogue"),
                       ("duration", "duration"), ("branches", "branch.add")):
        lx, ly, lw, lh = widgets["story.label." + label]
        x, y, w, h = widgets["story." + key]
        assert lx + lw < x and y <= ly + lh / 2 <= y + h, (label, (lx, ly, lw, lh), (x, y, w, h))
        assert .29 <= (x - lx) / (x + w - lx) <= .36, (label, lx, x, w)
        fields[label] = (lx, x, x + w)
    assert all(max(column) - min(column) <= 1 for column in zip(*fields.values())), fields
    report["toolbar"] = dict(strip=strip, binding=binding, row={k: widgets[k] for k in row}, columns=fields)
    capture(host, report, "toolbar")

    tools = ("story.choice.open", "story.variable.open", "story.cast.open", "story.check", "story.locale.export",
             "story.locale.kit", "story.asset.open", "story.asset.revert", "story.source.watch",
             "story.source.reload", "story.workspace.expand")
    assert all(key not in widgets for key in tools)
    host.click("story.overflow")
    menu = canvas.widgets()
    assert all(key in menu for key in tools)
    assert all(menu[a][1] < menu[b][1] for a, b in zip(tools, tools[1:]))
    capture(host, report, "overflow")
    canvas.key("Escape")
    host.click("story.play-options")
    choice = canvas.widgets()["story.play-current"]
    assert choice[1] >= strip[1] + strip[3] - 1, (choice, strip)
    assert abs(choice[0] - widgets["story.play-story"][0]) < 10, choice
    capture(host, report, "play-options")
    canvas.key("Escape")

    host.click("story.mode.timeline")
    state = wait(host, lambda s: "story.timeline.playhead" in s["widgets"])
    assert state["storyTimeline"]["node"] == "start"
    host.click("story.timeline.playhead")
    assert 0 < host.workspace()["storyTimeline"]["seconds"] < 1.5
    host.click("story.timeline.rewind")
    assert host.workspace()["storyTimeline"]["seconds"] == 0
    host.click("story.timeline.play")
    wait(host, lambda s: s["storyTimeline"]["seconds"] > 0)
    host.click("story.timeline.rewind")
    capture(host, report, "timeline")
    host.click("story.mode.writing")
    host.click("story.node.add")
    menu = canvas.widgets()
    trigger, search = menu["story.node.add"], menu["story.command.search"]
    assert trigger[1] + trigger[3] <= search[1] and abs(search[0] - trigger[0]) < 12, (trigger, search)
    assert all("story.node.create." + key in menu for key in ("dialogue", "choice"))
    assert any(k.startswith("story.command.create.") for k in menu)
    capture(host, report, "node-types")
    original = host.edit("story.describe")
    host.click("story.node.create.dialogue")
    added = host.edit("story.describe")
    new_id = added["document"]["nodes"][1]["id"]
    assert new_id in added["positions"] and not added["pendingRoutes"]
    assert host.workspace()["storyGraph"]["node"] == new_id
    assert "story.dialogue" in canvas.widgets()
    host.edit("history.undo")
    restored = host.edit("story.describe")
    for key in ("document", "positions", "dirty"):
        assert restored[key] == original[key], key
    wait(host, lambda s: s["storyGraph"]["node"] == "start")
    host.click("story.node.add")
    host.click("story.node.create.choice")
    draft = host.edit("story.describe")
    assert draft["pendingRoutes"] and "choices" in draft["document"]["nodes"][1]
    assert host.workspace()["storyGraph"]["node"] == draft["document"]["nodes"][1]["id"]
    host.click("story.overflow")
    host.click("story.graph.discard")
    assert not host.edit("story.describe")["pendingRoutes"]
    host.click("story.graph.fit")


def graph(host, file, report):
    host.click("story.overflow")
    host.click("story.workspace.expand")
    canvas = Canvas(host, "story.graph", "story.graph")
    before = file.read_bytes()
    toolbar(host, canvas, report)
    assert file.read_bytes() == before
    line, item = create(host, canvas, report, "dialogue", (.12, .14))
    assert "story.graph.hint" not in canvas.widgets()
    assert file.read_bytes() == before
    host.click(item)
    canvas.key("F")
    fit = host.workspace()["storyGraph"]
    assert fit["zoom"] <= 1 and fit["node"] == line
    report["frameAll"] = True
    host.click(item, button="right")
    capture(host, report, "node-menu")
    for key in ("entry", "duplicate", "play", "disconnect", "delete"):
        assert "story.graph.context." + key in canvas.widgets()
    host.click("story.graph.context.entry")
    assert host.edit("story.describe")["document"]["start"] == line
    host.click(item, button="right")
    host.click("story.graph.context.duplicate")
    duplicate = host.workspace()["storyGraph"]["node"]
    assert duplicate != line
    doc = host.edit("story.describe")
    index, = (i for i, row in enumerate(doc["document"]["nodes"], 1) if row["id"] == duplicate)
    host.click("story.graph.node." + str(index), button="right")
    host.click("story.graph.context.delete")
    assert len(host.edit("story.describe")["document"]["nodes"]) == 2
    report["contextDelete"] = True
    host.click("story.graph.fit")
    host.click(item)
    canvas.key("Delete")
    doc = host.edit("story.describe")
    assert len(doc["document"]["nodes"]) == 1 and not doc["positions"] and doc["document"]["start"] == "start"
    assert host.workspace()["nodeCount"] == 1
    report["deleteKey"] = True
    host.click("story.graph.fit")
    for kind in ("choice", "command"):
        node, item = create(host, canvas, report, kind, (.12, .14), kind.swapcase())
        doc = host.edit("story.describe")
        assert doc["pendingRoutes"] and ("choices" if kind == "choice" else "command") in doc["document"]["nodes"][1]
        assert file.read_bytes() == before
        host.click("story.overflow")
        host.click("story.graph.discard")
        assert not host.edit("story.describe")["pendingRoutes"]
        host.click("story.graph.fit")
    second, item = create(host, canvas, report, "second", (.1, .2))
    canvas.wire("out.1.1", "in.2.1")
    assert host.edit("story.describe")["document"]["nodes"][0]["next"] == second
    host.click(item, button="right")
    host.click("story.graph.context.disconnect")
    assert "next" not in host.edit("story.describe")["document"]["nodes"][0]
    canvas.wire("out.1.1", "in.2.1")
    capture(host, report, "edited")
    host.click("story.asset.save")
    assert not host.edit("story.describe")["dirty"] and file.read_bytes() != before
    assert json.loads(file.read_bytes())["value"]["editorPositions"][second] == report["created"]["second"]["position"]
    host.click(item, button="right")
    host.click("story.graph.context.play")
    state = wait(host, lambda s: s["storyPlayback"]["playing"])
    assert state["storyPlayback"]["instances"][0]["node"] == second
    host.click("stop")
    wait(host, lambda s: not s["storyPlayback"]["instances"])
    report["playFromHere"] = second


def reopened(host, report):
    open_panel(host, "story-writing", "story.asset.binding")
    story = host.edit("story.describe")
    assert story["asset"] == report["asset"] and story["director"] == report["director"]
    assert story["positions"][report["playFromHere"]] == report["created"]["second"]["position"]
    # The panel's primary action and the global Play command both start at the entry.
    host.click("story.play-story")
    state = wait(host, lambda s: "story.play.next" in s["widgets"])
    assert state["storyPlayback"]["instances"][0]["node"] == "start"
    host.click("stop")
    wait(host, lambda s: not s["storyPlayback"]["instances"])
    open_panel(host, "story-writing", "story.asset.binding")
    host.click("play")
    state = wait(host, lambda s: "story.play.next" in s["widgets"])
    assert state["storyPlayback"]["instances"][0]["node"] == "start"
    capture(host, report, "play")
    host.click("story.play.next")
    assert host.workspace()["storyPlayback"]["instances"][0]["node"] == report["playFromHere"]
    host.click("story.play.next")
    assert not host.workspace()["storyPlayback"]["playing"]
    host.click("stop")
    report["reopened"] = True
    host.edit("settings.set", name="editor.language", value=1)
    host.frames()
    open_panel(host, "story-writing", "story.asset.binding")
    state = host.workspace()
    assert state["panels"]["story-writing"]["title"] == "故事圖###story-writing"
    assert state["storySource"]["asset"] == report["asset"]
    capture(host, report, "traditional")
    host.click("story.overflow")
    assert "story.choice.open" in host.workspace()["widgets"]
    capture(host, report, "traditional-overflow")
    Canvas(host, "story.graph", "story.graph").key("Escape")
    host.click("story.graph.node.1", button="right")
    capture(host, report, "traditional-menu")
    Canvas(host, "story.graph", "story.graph").key("Escape")
    host.edit("settings.set", name="editor.language", value=0)
    host.frames()
    assert host.workspace()["panels"]["story-writing"]["title"] == "Story Graph###story-writing"
    report["languages"] = [0, 1, 0]

    host.edit("settings.set", name="editor.scale", value=2.0)
    # A DPI change rebuilds the dock tree and reselects the Scene tab.
    host.frames(12)
    open_panel(host, "story-writing", "story.overflow")
    widgets = host.workspace()["widgets"]
    x, y, w, h = widgets["story.graph"]
    for item in ("story.graph.node.1", "story.graph.node.2"):
        cx, cy, cw, ch = widgets[item]
        assert x <= cx < cx + cw <= x + w and y <= cy < cy + ch <= y + h, (item, widgets[item])
    assert host.edit("story.describe")["positions"] == story["positions"]
    host.click("story.overflow")
    host.click("story.node.inspector")
    wait(host, lambda s: "story.dialogue" in s["widgets"])
    capture(host, report, "compact")
    fill(host, "story.dialogue", "Draft at 200 percent")
    host.click("story.node.inspector.close")
    doc = host.edit("story.describe")
    assert doc["dirty"] and doc["document"]["nodes"][0]["text"] == "Draft at 200 percent"
    host.click("story.overflow")
    host.click("story.asset.revert")
    host.click("story.asset.revert.cancel")
    assert host.edit("story.describe")["dirty"]
    host.click("story.overflow")
    host.click("story.asset.revert")
    host.click("story.asset.revert.confirm")
    assert host.edit("story.describe")["document"] == story["document"]
    host.edit("settings.set", name="editor.scale", value=1.0)
    host.frames(12)
    open_panel(host, "story-writing", "story.dialogue")
    assert not host.workspace()["storySource"]["dirty"]
    report["compactInspector"] = True


def unbound(host, report):
    open_panel(host, "story-writing", "story.asset.empty")
    host.click("story.asset.empty", offset=[78, 17])
    host.click("story.asset.pick." + report["asset"])
    wait(host, lambda s: "story.overflow" in s["widgets"])
    host.click("story.overflow")
    state = wait(host, lambda s: "story.asset.attach" in s["widgets"])
    assert not state["storySource"]["director"] and state["nodeCount"] == 0
    capture(host, report, "unbound")
    host.click("story.asset.attach")
    state = wait(host, lambda s: s["storySource"]["director"] and s["nodeCount"] == 1)
    assert state["storySource"]["asset"] == report["asset"]
    report["openExisting"] = True

    def edit_graph(action, **parameters):
        version = host.edit("story.describe")["generation"]
        return host.edit("story.graph." + action, generation=version, **parameters)

    # The preview runs a valid unsaved graph. Neither preview nor Stop should
    # publish it or lose the disk version that the scene director will load.
    path = Path(host.edit("story.describe")["path"])
    before = path.read_bytes()
    branch = edit_graph("create", kind="choice", x=-75, y=115)["node"]
    edit_graph("route", node=branch, choice=0, next="start", input="in")
    edit_graph("route", node=branch, choice=1, next=report["playFromHere"], input="in")
    draft = host.edit("story.describe")
    assert draft["dirty"] and not draft["pendingRoutes"]
    options = next(line["choices"] for line in draft["document"]["nodes"] if line["id"] == branch)
    buttons = ["story.play.choice." + item.get("id", str(index)) for index, item in enumerate(options, 1)]
    host.edit("story.preview.play", node=branch)
    state = wait(host, lambda s: all(key in s["widgets"] for key in buttons))
    assert state["storyPlayback"]["instances"][0]["node"] == branch
    capture(host, report, "options")
    host.click(buttons[1])
    assert host.workspace()["storyPlayback"]["instances"][0]["node"] == report["playFromHere"]
    host.click("story.play.next")
    host.click("stop")
    wait(host, lambda s: not s["storyPlayback"]["instances"])
    assert host.edit("story.describe")["document"] == draft["document"] and path.read_bytes() == before
    host.edit("story.revert")
    assert not host.edit("story.describe")["dirty"]
    report["unsavedChoice"] = branch

    # Mount the other file on an existing empty GameObject, then undo just
    # the component addition. The original director and both files survive.
    host.click("outliner.create")
    host.click("preset.empty")
    selected = host.workspace()["activeSelection"]
    assert selected and selected != state["storyPlayback"]["instances"][0]["director"]
    host.edit("story.open", asset=report["doubleClick"])
    open_panel(host, "story-writing", "story.overflow")
    host.click("story.overflow")
    assert "story.asset.attachSelected" in host.workspace()["widgets"]
    host.click("story.asset.attachSelected")
    mounted = wait(host, lambda s: s["storySource"]["director"] == selected)
    assert mounted["nodeCount"] == 2 and mounted["storySource"]["asset"] == report["doubleClick"]
    host.edit("history.undo")
    restored = wait(host, lambda s: s["storySource"]["asset"] == report["asset"])
    assert restored["nodeCount"] == 2 and path.read_bytes() == before
    assert len(list(path.parent.glob("*.story.azluadata"))) == 2
    report["attachSelected"] = selected

    # The component registry must also serve the ordinary Add Component
    # menu and asset picker, even if the panel never creates this director.
    if restored["activeSelection"] != selected:
        host.edit("node.select", id=selected)
        host.frames()
    host.click("component.add")
    fill(host, "component.add.search", "Story Director")
    host.click("component.add.azure.story-director")
    prefix = "azure.story-director."
    combo = "reference.combo." + prefix + "storyAsset"
    if combo not in host.workspace()["widgets"]:
        host.click("component.azure.story-director")
    widgets = wait(host, lambda s: combo in s["widgets"])["widgets"]
    assert all("field." + prefix + name in widgets for name in ("playOnAwake", "entryNode"))
    host.click(combo)
    other, = (p for p in path.parent.glob("*.story.azluadata") if p != path)
    host.click("reference.option." + prefix + "storyAsset.assets:/" + other.name)
    host.click("component.open.azure.story-director")
    new_binding = wait(host, lambda s: s["storySource"]["director"] == selected)
    assert new_binding["storySource"]["asset"] == report["doubleClick"]
    assert new_binding["nodeCount"] == 2 and path.read_bytes() == before
    capture(host, report, "manual-binding")
    report["manualBinding"] = True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, help="Keep the window replay and screenshots")
    args = parser.parse_args()
    program = args.executable.resolve(strict=True)
    if args.output:
        replay(program, args.output.resolve())
    else:
        with tempfile.TemporaryDirectory(prefix="story-director-") as temporary:
            replay(program, Path(temporary) / "replay")


def replay(program, output):
    output.mkdir(parents=True, exist_ok=False)
    project = copy_project(engine_paths.ROOT / "examples/empty-3d", output / "fixture", ["narrative"])
    report = dict(binary=digest(program), captures={}, created={}, passed=False)
    try:
        for name in ("edit", "reopen", "unbound"):
            if name == "unbound":
                # Open the same disk asset in the empty scene on a fresh project copy.
                saved = project.parent / "assets"
                project = copy_project(engine_paths.ROOT / "examples/empty-3d", output / "independent", ["narrative"])
                for source in saved.glob("*.story.azluadata*"):
                    shutil.copy2(source, project.parent / "assets" / source.name)
            with GraphHost(program, project, output / name, startup_timeout=65) as host:
                try:
                    if name == "edit":
                        file = binding(host, project.parent / "assets", report)
                        graph(host, file, report)
                    elif name == "reopen":
                        reopened(host, report)
                    else:
                        unbound(host, report)
                    assert not host.workspace()["uiErrors"]
                except Exception:
                    if host.process.poll() is None:
                        (host.output / "failed.json").write_text(json.dumps(host.workspace(), ensure_ascii=False), encoding="utf-8")
                        capture(host, report, "failed")
                    raise
            for log in ("stdout.log", "stderr.log"):
                lines = (output / name / log).read_text(encoding="utf-8", errors="replace").splitlines()
                errors = [line for line in lines if "[imgui-error]" in line]
                assert not errors, errors[:4]
        assert report["binary"] == digest(program)
        report["passed"] = True
    finally:
        (output / "summary.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print("PASS Story Director window", report["created"])


if __name__ == "__main__":
    main()
