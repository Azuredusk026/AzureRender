"""Exercise the three shipping graph editors using actual projected ImGui input."""
import argparse
import json
import math
from pathlib import Path
import sys

import engine_paths
from PIL import Image
from graph_input import Canvas, GraphHost, open_panel, plus
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest, screenshot

ROOT = engine_paths.ROOT
sys.path.insert(0, str(ROOT / "tests/material_graph"))
sys.path.insert(0, str(ROOT / "tests/plugins"))
import plugin_host
import window_host


class Replay:
    def __init__(self, host, case, report):
        self.host, self.case, self.report = host, case, report
        prefix = {"narrative": "story.graph", "material": "mg", "animator": "animator"}[case]
        self.canvas = Canvas(host, prefix, "story.graph" if case == "narrative" else None)
        self.command = prefix.split(".")[0] + ".describe"
        self.table = "document" if case == "narrative" else "graph"
        self.count = host.workspace()["nodeCount"]

    def read(self):
        return self.host.edit(self.command)

    def graph(self):
        return self.read()[self.table]

    def snapshot(self):
        doc = self.read()
        return doc[self.table], doc["positions"], doc.get("pendingRoutes", False)

    def click(self, name, **kwargs):
        menu_keys = {
            "mg": {"expand", "new", "browse", "add", "undo", "redo"},
            "animator": {"expand", "source", "copy", "create", "bound", "undo", "redo", "fit"},
        }
        prefix, _, item = name.partition(".")
        if item in menu_keys.get(prefix, ()):
            self.host.click(prefix + ".overflow")
        rows = self.canvas.widgets()
        assert name in rows, (name, sorted(k for k in rows if k.startswith(("mg.", "animator.", "story.")))[:95])
        self.host.click(name, **kwargs)

    def shot(self, label):
        path = screenshot(self.host, self.case + "-" + label, keep_pointer=True)
        self.report["captures"][label] = dict(image=path.name, sha256=digest(path))
        return path

    def history(self, action, expected):
        if self.case == "narrative":
            self.click("menu.Edit")
            self.click("menu." + action.capitalize())
        else:
            self.click(self.canvas.prefix + action)
        now = self.snapshot()
        assert now == expected, (action, now, expected)
        self.report["history"].append(action)

    def connection(self, source, target, label, reject=False):
        graph = self.canvas
        self.click(graph.prefix + "fit")
        before = self.snapshot()
        version_key = "generation" if self.case == "narrative" else "revision"
        revision = self.read()[version_key]
        point = graph.point(target)
        if label == "snap":
            def cancel():
                assert graph.prefix + "snap" in graph.widgets()
                graph.key("Escape")
                assert graph.prefix + "preview" not in graph.widgets()

            graph.drag(graph.point(source), point, hover=cancel)
            assert self.snapshot() == before and self.read()[version_key] == revision
            self.report["escape"] = True

        def preview():
            assert self.snapshot() == before, "Held wire mutated graph"
            path = self.shot(label)
            # Check the rendered highlight, in addition to the observed port.
            x, y = map(round, point)
            with Image.open(path) as capture:
                patch = capture.crop((x-13, y-13, x+14, y+14)).convert("RGB")
            # Sample the ring outside the pin, so a blue number pin or
            # orange color pin cannot satisfy the highlight check itself.
            pixels = (patch.getpixel((13+i, 13+j)) for i in range(-11, 12) for j in range(-11, 12)
                      if 7 < math.hypot(i, j) < 11)
            count = sum((r > b+40 and r > g+40 and b+25 > g) if reject else (b > r+45 and b > 140)
                        for r, g, b in pixels)
            assert count >= 60, (label, point, count)
            self.report["captures"][label]["highlightPixels"] = count

        pins = graph.wire(source, target, rejected=reject, offset=(-12, 0), hover=preview)
        after = self.snapshot()
        assert (after == before) == reject, (label, before, after)
        if reject:
            assert self.read()[version_key] == revision, "An invalid wire entered history"
        self.report["wires"][label] = dict(ports=[source, target], points=pins, offset=-12, blocked=reject)
        if not reject:
            self.history("undo", before)
            self.history("redo", after)
        return after[0]

    def disconnects(self, wire, pin, detached):
        canvas = self.canvas
        original = self.snapshot()
        for gesture in ("context", "delete", "alt"):
            self.click(canvas.prefix + "fit")
            if gesture == "context":
                self.click(canvas.prefix + wire, button="right")
                self.shot("disconnect")
                self.click(canvas.prefix + "unlink")
            elif gesture == "delete":
                self.click(canvas.prefix + wire)
                canvas.key("Delete")
            else:
                point = canvas.point(pin)
                canvas.mouse(point)
                canvas.mouse(point, True, alt=True)
                canvas.mouse(point)
            cut = self.snapshot()
            assert cut != original and detached(cut[0]), (gesture, cut)
            assert self.host.workspace()["nodeCount"] == self.count, "Canvas Delete reached the scene"
            self.history("undo", original)
            if gesture == "context":
                self.history("redo", cut)
                self.history("undo", original)
            self.report["disconnects"].append(gesture)

    def movement(self, ids):
        canvas = self.canvas
        self.click(canvas.prefix + "fit")
        initial = self.snapshot()
        names = ["node." + str(i) for i in ids]

        def points():
            rows = canvas.widgets()
            return [canvas.point(name, rows) for name in names]

        x, y, w, h = canvas.widgets()[canvas.target]
        start = (x+5, y+5)
        finish = (x+w-5, y+h-5)
        before = points()

        def selection():
            assert canvas.prefix + "marquee" in canvas.widgets()
            self.shot("marquee")

        canvas.drag(start, finish, hover=selection)
        assert self.snapshot() == initial
        shift = (17, -15)

        def moving():
            assert self.snapshot() == initial
            for actual, origin in zip(points(), before):
                assert math.dist(actual, plus(origin, shift)) < 1.6, (actual, origin, shift)

        canvas.drag(before[0], plus(before[0], shift), hover=moving)
        moved = self.snapshot()
        assert moved[0] == initial[0] and moved[1] != initial[1]
        layout = moved[1].get("base", moved[1])
        assert len(layout) == len(names), (layout, names)
        self.history("undo", initial)
        self.history("redo", moved)
        self.click(canvas.prefix + "fit")
        fitted = points()
        for button in ("middle", "right"):
            anchor = (x+7, y+7)
            canvas.drag(anchor, plus(anchor, (23, 11)), button=button)
            assert math.dist(points()[0], plus(fitted[0], (23, 11))) < 1.6, (button, points(), fitted)
            canvas.key("F")
            assert math.dist(points()[0], fitted[0]) < 1.5, "F did not reframe"

        canvas.mouse(fitted[0])
        canvas.event("wheel", y=-1)
        zoomed = points()
        ratio = math.dist(*zoomed[:2]) / math.dist(*fitted[:2])
        error = math.dist(zoomed[0], fitted[0])
        assert abs(ratio - 1/1.18) < .012 and error < 1.4, (ratio, error, fitted, zoomed)
        canvas.key("F")
        assert math.dist(points()[0], fitted[0]) < 1.5
        for _ in range(2):
            self.host.call("input", event=dict(action="click", target=canvas.prefix+names[0]))
            self.host.frames(4)
        focused = canvas.point(names[0])
        assert abs(focused[0] - (x+w/2)) < 2 and math.dist(fitted[0], focused) > 10, (focused, fitted)
        canvas.key("F")
        assert math.dist(points()[0], fitted[0]) < 1.5
        assert self.snapshot() == moved
        self.report["navigation"] = dict(moved=len(layout), shift=shift, pan=["middle", "right"],
                                         zoom=ratio, anchorError=error, focus=focused, fit=True)
        self.shot("layout")

    def choose(self, widget, option, label):
        self.click(widget)
        assert option in self.canvas.widgets(), (widget, option)
        self.shot(label)
        self.host.call("input", event=dict(action="text", text="invalid:/misspelled.zzz"))
        self.host.frames(4)
        self.click(option)
        self.report["pickers"].append(widget)

def material(probe, root):
    h, click = probe.host, probe.click
    h.edit("node.select", id="sample")
    open_panel(h, "material-graph", "mg.overflow")
    click("mg.expand")
    click("mg.new")
    first = probe.read()
    assert first["path"] == "assets:/Graph.azurematerial"
    click("mg.new")
    assert probe.read()["path"] == "assets:/Graph-2.azurematerial"
    # Lexical order places Graph-2 before Graph. The actual project IDs
    # are generated dynamically, so verify the resource after opening it.
    click("mg.browse")
    probe.choose("mg.path", "mg.path.option.1", "choose")
    click("mg.open")
    assert probe.read()["asset"] == first["asset"] and probe.graph() == first["graph"]

    def add(kind):
        click("mg.add")
        click("mg.add." + kind)

    add("Constant")
    graph = probe.connection("out.3", "in.2.baseColor", "snap")
    assert graph["links"] == [{"pin": "baseColor", "from": 3, "to": 2}], graph
    probe.disconnects("wire.0", "out.3", lambda value: not value["links"])
    probe.movement([1, 2, 3])
    add("Math")
    add("Math")
    probe.connection("out.1", "in.4.a", "type", True)
    probe.connection("out.4", "in.5.a", "arithmetic")
    before = probe.snapshot()
    probe.connection("out.5", "in.4.b", "cycle", True)
    assert before == probe.snapshot()
    add("Texture")
    click("mg.field.asset")
    choices = [name for name in probe.canvas.widgets() if name.startswith("mg.texture.")]
    assert len(choices) == 1, choices
    click(choices[0])
    assert probe.graph()["nodes"][-1]["fields"]["asset"] == choices[0].split(".", 2)[2]
    probe.report["pickers"].append("mg.field.asset")
    click("mg.binding.save")
    doc = probe.read()
    assert not doc["error"] and not doc["pending"] and doc["path"] == first["path"]
    assert (root / "assets/Graph-2.azurematerial").is_file()


def animator(probe, root):
    h, click = probe.host, probe.click
    source = root / "assets/motion-51.json"
    original = source.read_bytes()
    open_panel(h, "animator-graph", "animator.overflow")
    click("animator.expand")
    click("animator.source")
    probe.choose("animator.file", "animator.file.option.0", "choose")
    click("animator.open")
    assert probe.graph() == json.loads(original)
    click("animator.copy")
    assert json.loads((root / "assets/Motion.json").read_bytes()) == json.loads(original)
    click("animator.create")
    assert probe.read()["asset"] == "assets:/Motion.azureanim"
    click("animator.save")
    assert (root / "assets/Motion.azureanim").is_file()
    click("animator.bound")
    assert probe.graph() == json.loads(original)
    click("animator.layer.1")
    had_mask = "animator.mask.remove.0" in probe.canvas.widgets()
    if had_mask:
        click("animator.mask.remove.0")
    probe.choose("animator.mask.path", "animator.mask.option.0", "bone")
    click("animator.mask.add")
    assert probe.graph()["graphLayers"][0]["mask"][0]["path"]
    click("animator.undo")
    if had_mask:
        click("animator.undo")
    assert probe.graph() == json.loads(original)
    click("animator.layer.0")
    plugin_host.enter(h, "animator.parameter.name", "Onward")
    click("animator.parameter.add")
    plugin_host.enter(h, "animator.state.name", "Terminal")
    click("animator.state.add")
    graph = probe.connection("out.3", "in.4", "snap")
    added = graph["transitions"][-1]
    assert len(graph["transitions"]) == 2 and (added["from"], added["to"]) == ("lift", "Terminal")
    probe.connection("out.4", "in.2", "cycle", True)
    probe.connection("out.2", "out.3", "direction", True)
    probe.connection("out.1", "in.2", "any-cycle", True)
    click("animator.wire.0")
    probe.canvas.key("Delete")
    assert probe.graph() == graph, "Entry lost its default transition"
    probe.disconnects("wire.2", "out.3", lambda value: value["transitions"] == graph["transitions"][:-1])
    probe.movement(range(5))
    assert source.read_bytes() == original
    click("animator.save")
    assert json.loads(source.read_bytes()) == graph


def book_fixture(folder):
    manifest = copy_project(ROOT / "examples/narrative", folder, ["narrative"])
    command_file = folder / "assets/commands.azluadata"
    schema = json.loads(command_file.read_bytes())
    commands = {row["id"]: row for row in schema["value"]["commands"]}
    give = commands["GiveItem"]
    for command in (give, commands["ModifyStat"]):
        command["parameters"].append(dict(id="stagePath", label="Stage", type="string",
                                          default="assets:/stage.azurelevel"))
    command_file.write_text(json.dumps(schema), encoding="utf-8")
    table = folder / "assets/graph.azluadata"
    document = json.loads(table.read_bytes())
    book = document["value"]
    params = {item["id"]: item["default"] for item in give["parameters"]}
    call = dict(type="GiveItem", params=params, routes=dict(done=dict(next="end", input="in")))
    book["nodes"].insert(1, dict(id="award", command=call))
    book["chapters"][0]["scenes"][0]["nodes"].insert(1, "award")
    table.write_text(json.dumps(document, indent=2), encoding="utf-8")
    return manifest


def narrative(probe, root):
    h, click = probe.host, probe.click
    table = root / "assets/graph.azluadata"
    original = table.read_bytes()
    open_panel(h, "story-writing", "story.overflow")
    click("story.overflow")
    click("story.workspace.expand")
    graph = probe.connection("out.1.1", "in.2.1", "snap")
    assert graph["nodes"][0]["next"] == "award" and table.read_bytes() != original
    probe.connection("out.2.2000", "in.1.1", "cycle", True)
    probe.connection("out.1.1", "out.2.2000", "direction", True)
    probe.disconnects("wire.1", "out.1.1", lambda doc: "next" not in doc["nodes"][0])
    probe.movement((1, 2, 3))

    click("story.graph.node.2")
    assert h.edit("workbench.sequence")["node"] == "award"
    before = table.read_bytes()
    for field, value in (("Branches", []), ("routes", {"done": {"next": "start"}}),
                         ("ports", []), ("input", "broken"), ("command", {"type": "GiveItem"})):
        h.edit("story.node.patch", passed=False, node="award", field=field, value=value)
        rejection = h.evidence[-1]["response"]
        assert not rejection["passed"] and "StaleVersion" not in str(rejection)
    assert table.read_bytes() == before
    rows = probe.canvas.widgets()
    assert "story.command.output.done" in rows
    assert not any(i.startswith(("story.command.output.done.", "story.command.input.")) for i in rows)
    probe.shot("branches")
    click("story.command.output.done")
    probe.canvas.event("text", text="damaged")
    assert h.edit("workbench.sequence")["node"] == "end" and table.read_bytes() == before
    probe.report["readonly"] = ["Branches", "routes", "ports", "input", "command", "locate"]
    click("story.graph.fit")
    click("story.graph.node.2")
    widget = "story.command.param.stagePath"
    for option in range(2):
        probe.choose(widget, widget+".option."+str(option), "choose"+str(option))
        assert table.read_bytes() == before
        click("story.command.apply")
        if table.read_bytes() != before:
            break
    changed = probe.graph()["nodes"][1]["command"]
    selected = changed["params"]["stagePath"]
    assert selected != "assets:/stage.azurelevel" and selected.startswith("assets:/")
    assert (root / "assets" / selected.split(":/")[1]).is_file()
    assert changed["routes"] == graph["nodes"][1]["command"]["routes"]
    click("story.graph.fit")
    click("story.graph.node.1")
    for index, target in enumerate((2, 3)):
        before = table.read_bytes()
        click("story.branch.add")
        draft = probe.read()
        choice = draft["document"]["nodes"][0]["choices"][index]
        assert draft["pendingRoutes"] and table.read_bytes() == before and "next" not in choice
        assert "story.graph.pending" in probe.canvas.widgets()
        if not index:
            probe.shot("draft")
        probe.connection(f"out.1.{100+index}", f"in.{target}.1", "choice"+str(index))
        assert table.read_bytes() != before and not probe.read()["pendingRoutes"]
    full = probe.snapshot()
    choices = full[0]["nodes"][0]["choices"]
    assert len({item["id"] for item in choices}) == 2
    before = table.read_bytes()
    click("story.branch.remove.1")
    reduced = probe.snapshot()
    assert reduced[0]["nodes"][0]["choices"] == choices[1:] and choices[1]["next"] == "end"
    assert "story.graph.out.1.101" not in probe.canvas.widgets()
    probe.history("undo", full)
    assert table.read_bytes() == before
    probe.history("redo", reduced)
    probe.report["choices"] = {"before": choices, "surviving": choices[1]["id"]}
    click("story.mode.timeline")
    lane = "story.timeline.cue:ModifyStat"
    click(lane + ".add")
    initial = probe.snapshot()
    click(lane + ".0")
    click("story.timeline.edit")
    widget = "story.timeline.property.stagePath"
    probe.choose(widget, widget+".option."+str(option), "timeline")
    assert probe.snapshot() == initial
    click("story.timeline.apply")
    assert probe.graph()["nodes"][0]["cues"][0]["params"]["stagePath"] == selected
    probe.history("undo", initial)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=("material", "animator", "narrative"), required=True)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    case = args.case
    program = args.executable.resolve()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    folder = output / "fixture"
    if case == "material":
        manifest = window_host.fixture(folder, True)
    elif case == "animator":
        _, manifest = plugin_host.project(output, ["animator_graph"])
    else:
        manifest = book_fixture(folder)
    report = dict(case=case, binary=digest(program), captures={}, history=[], disconnects=[],
                  wires={}, pickers=[], passed=False)
    try:
        with GraphHost(program, manifest, output / "edit", startup_timeout=65) as host:
            replay = Replay(host, case, report)
            {"narrative": narrative, "animator": animator, "material": material}[case](replay, manifest.parent)
            assert not host.workspace()["uiErrors"]
            assert host.workspace()["nodeCount"] == replay.count
        assert report["binary"] == digest(program)
        report["passed"] = True
    finally:
        (output / "summary.json").write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print("PASS", case, report["navigation"], report["disconnects"], report["pickers"])


if __name__ == "__main__":
    main()
