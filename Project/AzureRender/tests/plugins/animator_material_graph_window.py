"""Replay Animator and Shader Graph creation in the Release editor window."""
import json
import math
import subprocess
from unittest.mock import patch

from plugin_host import arguments, capture, project, report, wait_for
from graph_input import Canvas, GraphHost, open_panel


def menu_action(host, key):
    prefix = key.partition(".")[0] + "."
    assert key not in host.workspace()["widgets"], key
    host.click(prefix + "overflow")
    assert key in host.workspace()["widgets"], key
    host.click(key)


def check_strip(host, prefix, *, dpi=1):
    rows = host.workspace()["widgets"]
    binding = rows[prefix + ".binding"]
    left, top, width, height = rows[prefix + ".toolbar"]
    assert binding[1] + binding[3] <= top + 1 and binding[3] <= 26*dpi + 1, binding
    assert abs(height - 28*dpi) <= 1, (prefix, height)
    tools = ("play", "step", "reset", "layers") if prefix == "animator" else ("graph", "cameras", "fit")
    previous = left
    for key in (*tools, "overflow"):
        x, y, w, h = rows[prefix + "." + key]
        assert w > 0 and x >= previous - 1 and x + w <= left + width + 1, (key, x, previous, width)
        assert abs((y+h/2) - (top+height/2)) <= 1.5, (key, y, h, top, height)
        previous = x + w
    assert abs(previous - left - width) <= 2, (prefix, previous, left, width)
    for key in ("undo", "redo", "expand", "reload", "copy", "open", "folder", "add"):
        assert prefix + "." + key not in rows, (prefix, key)


def check_field(host, key):
    rows = host.workspace()["widgets"]
    label = rows[key + ".label"]
    control = rows[key]
    assert label[0] + label[2] <= control[0] and label[2] > 0, (key, label, control)
    assert label[1] < control[1] + control[3] and control[1] < label[1] + label[3], (key, label, control)


def clean_capture(host, label):
    host.call("input", event=dict(action="mouse", target="menu.Help", down=False, offset=[140, 0]))
    host.frames()
    return capture(host, label)


def create_asset(host, folder, kind, suffix):
    before = set(folder.glob("*" + suffix))
    host.click("menu.Assets")
    host.click("menu.assets.new")
    host.click("asset.new." + kind)
    source, = set(folder.glob("*" + suffix)) - before
    identity = json.loads(source.with_name(source.name + ".azmeta").read_bytes())["id"]
    target = "asset." + identity
    assert source.stat().st_size
    wait_for(host, lambda w: w["contentNavigation"]["selected"] == [identity] and target in w["widgets"])
    host.click("tab.viewport")
    # Two ImGui clicks within its double-click interval, without a document command.
    for _ in range(2):
        host.call("input", event=dict(action="click", target=target))
        host.frames(3)
    host.frames()
    return identity, "assets:/" + source.name


def ping(host, save, asset):
    # Ping sits immediately to the left of Save in the shared binding bar.
    width = host.workspace()["widgets"][save][2]
    host.click(save, offset=[-width - 5, 0])
    wait_for(host, lambda w: w["contentNavigation"]["selected"] == [asset] and
             "asset." + asset in w["widgets"], seconds=5)


def background(canvas):
    x, y, width, height = canvas.widgets()[canvas.target]
    point = (x + width * .14, y + height * .13)
    canvas.host.click(canvas.target, button="right", offset=[-.36 * width, -.37 * height])
    anchor = canvas.point("background-context")
    assert all(abs(a - b) < 2 for a, b in zip(point, anchor)), (point, anchor)
    return anchor


def reframe_and_zoom(canvas, menu, first):
    original = canvas.point("node.2")
    x, y, _, _ = canvas.widgets()[canvas.target]
    canvas.drag((x+7, y+7), (x+47, y+34), button="middle")
    assert math.dist(original, canvas.point("node.2")) > 40
    background(canvas)
    if menu == "mg.context.entries":
        # Surface outputs must be absent, even when explicitly searched.
        canvas.event("text", text="PBR")
        canvas.key("Enter")
        assert "mg.node.3" not in canvas.widgets()
    # Both menus end in the canvas's shared Frame All row.
    canvas.host.click(menu, offset=[0, canvas.widgets()[menu][3]/2+10])
    assert math.dist(original, canvas.point("node.2")) < 1.5
    separation = math.dist(original, canvas.point(first))
    canvas.mouse((x+20, y+20))
    canvas.event("wheel", y=-1)
    scale = math.dist(canvas.point("node.2"), canvas.point(first)) / separation
    assert .75 < scale < .95
    return scale


def check_position(canvas, node, anchor, scale):
    # The node observer marks the centre of the header. The context anchor
    # is the top left of the new card at the current canvas zoom.
    x, y = canvas.point("node." + str(node))
    expected = anchor[0]+119*scale, anchor[1]+23*scale
    assert math.dist((x, y), expected) < 1.5, (x, y, expected)


def animator(host, folder, shots):
    def doc():
        return host.edit("animator.describe")

    host.edit("node.select", id="mesh-51")
    open_panel(host, "animator-graph", "animator.overflow")
    menu_action(host, "animator.expand")
    shots.append(capture(host, "animator-empty"))
    host.click("animator.empty", offset=[-48, 16])
    opened = doc()
    assert opened["opened"] and opened["node"] == "mesh-51" and opened["clips"] == 2, opened
    check_strip(host, "animator")
    source, = folder.glob("*.azureanim")
    assert json.loads(source.read_bytes()) == opened["graph"]
    host.edit("document.save")
    scene = json.loads((folder / "scene.azurelevel").read_bytes())
    actor = next(n for n in scene["nodes"] if n["id"] == "mesh-51")
    binding = actor["components"]["azure.animator"]["data"]
    assert binding["state"] == opened["graph"]["initial"]
    assert binding["asset"] == "assets:/" + source.name + ".json"
    runtime = source.with_name(source.name + ".json")
    assert runtime.read_bytes() == source.read_bytes()
    canvas = Canvas(host, "animator")
    scale = reframe_and_zoom(canvas, "animator.context.create", "node.0")
    anchor = background(canvas)
    host.click("animator.context.create")
    host.click("animator.context.empty")
    created = doc()
    assert len(created["graph"]["states"]) == 2 and "3" in created["positions"]["base"], created
    assert created["view"]["selectedNode"] == 3
    check_position(canvas, 3, anchor, scale)
    check_field(host, "animator.state.rename")
    check_field(host, "animator.state.loop")
    shots.append(clean_capture(host, "animator-inspector"))
    for node in (0, 1):
        host.click(f"animator.node.{node}")
        canvas.key("Delete")
        assert doc()["graph"] == created["graph"]
    host.click("animator.node.3", button="right")
    shots.append(capture(host, "animator-state"))
    host.click("animator.context.default")
    changed = doc()["graph"]
    assert changed["initial"] == changed["states"][1]["name"]
    host.click("animator.node.3", button="right")
    host.click("animator.context.delete")
    assert doc()["graph"] == opened["graph"]
    menu_action(host, "animator.undo")
    assert doc()["graph"] == changed
    host.click("animator.node.3")
    canvas.key("Delete")
    assert doc()["graph"] == opened["graph"]
    menu_action(host, "animator.undo")
    host.click("animator.save")
    assert json.loads(source.read_bytes()) == changed and not doc()["dirty"]
    assert runtime.read_bytes() == source.read_bytes()
    host.edit("node.select", id="node-21")
    host.frames()
    controls = canvas.widgets()
    bar, save = controls["animator.binding"], controls["animator.save"]
    # The binding pill is centred in the second column, before Ping and Save.
    # A fixed fraction of the entire expanded window lands in its left margin.
    chip = bar[0] + .75 * (save[0] - bar[0] - save[2])
    host.click("animator.binding", offset=[chip - bar[0] - bar[2] / 2, 0])
    assert host.workspace()["selection"] == ["mesh-51"]
    ping(host, "animator.save", json.loads(source.with_name(source.name + ".azmeta").read_bytes())["id"])
    identity, path = create_asset(host, folder, "animator-controller", ".azureanim")
    assert doc()["asset"] in (identity, path) and not doc()["node"], doc()
    assert "animator.canvas" in canvas.widgets()
    host.edit("node.select", id="mesh-51")
    host.frames()
    menu_action(host, "animator.attach")
    assert doc()["node"] == "mesh-51" and doc()["asset"] == path and not doc()["dirty"]
    controller = folder / path.split(":/", 1)[1]
    paired = controller.with_name(controller.name + ".json")
    assert paired.read_bytes() == controller.read_bytes()
    menu_action(host, "animator.undo")
    assert not doc()["node"] and paired.is_file()
    host.click("tab.viewport")
    host.frames()
    if "component.open.azure.animator" not in canvas.widgets():
        host.click("tab.inspector")
    host.click("component.open.azure.animator")
    assert doc()["node"] == "mesh-51" and doc()["graph"] == changed
    assert "animator.canvas" in canvas.widgets()


def shader(host, folder, shots):
    def doc():
        return host.edit("mg.describe")

    host.edit("node.select", id="mesh-51")
    open_panel(host, "material-graph", "mg.overflow")
    menu_action(host, "mg.expand")
    shots.append(capture(host, "shader-empty"))
    host.click("mg.empty", offset=[-48, 16])
    original = doc()
    assert original["sourceAsset"] and (folder / "Graph.azmatgraph").is_file(), original
    check_strip(host, "mg")
    canvas = Canvas(host, "mg")
    host.click("mg.node.2")
    canvas.key("Delete")
    assert doc()["graph"] == original["graph"]
    scale = reframe_and_zoom(canvas, "mg.context.entries", "node.1")
    anchor = background(canvas)
    canvas.event("text", text="sCaLaR")
    shots.append(capture(host, "shader-search"))
    # The filtered child contains one category heading and one selectable result.
    host.click("mg.context.entries", offset=[0, 10])
    added = doc()
    assert added["graph"]["nodes"][-1]["kind"] == "Scalar" and "3" in added["positions"], added
    assert "mg.field.value" in canvas.widgets()
    check_field(host, "mg.field.value")
    shots.append(clean_capture(host, "shader-inspector"))
    check_position(canvas, 3, anchor, scale)
    host.click("mg.node.3", button="right")
    host.click("mg.context.duplicate")
    duplicate = doc()["graph"]["nodes"][-1]
    assert duplicate["id"] == 4 and duplicate["fields"] == added["graph"]["nodes"][-1]["fields"]
    host.click("mg.node.4", button="right")
    host.click("mg.context.delete")
    assert doc()["graph"]["nodes"] == added["graph"]["nodes"]
    # A mixed marquee deletes both editable nodes together and keeps Surface.
    x, y, width, height = canvas.widgets()[canvas.target]
    canvas.drag((x+5, y+5), (x+width-5, y+height-5))
    canvas.key("Delete")
    assert doc()["graph"]["nodes"] == [original["graph"]["nodes"][1]]
    menu_action(host, "mg.undo")
    assert doc()["graph"]["nodes"] == added["graph"]["nodes"]
    host.click("mg.node.3")
    canvas.key("Delete")
    assert doc()["graph"]["nodes"] == original["graph"]["nodes"]
    host.click("mg.node.1", button="right")
    host.click("mg.context.disconnect")
    assert not doc()["graph"]["links"]
    menu_action(host, "mg.undo")
    assert doc()["graph"]["links"] == original["graph"]["links"]
    host.click("mg.binding.save")
    assert json.loads((folder / "Graph.azmatgraph").read_bytes())["graph"] == doc()["graph"]
    ping(host, "mg.binding.save", original["sourceAsset"])
    identity, path = create_asset(host, folder, "shader-graph", ".azmatgraph")
    opened = doc()
    assert opened["sourceAsset"] == identity and opened["sourcePath"] == path, opened
    assert opened["asset"] != original["asset"] and "mg.canvas" in canvas.widgets()


def compact_host(executable, manifest, output):
    # Override only the stock host's launch dimensions and UI scale.
    start = subprocess.Popen

    def compact(command, *args, **kwargs):
        command = list(command)
        command[command.index("--width")+1] = "1280"
        command[command.index("--height")+1] = "720"
        kwargs["env"]["AZURERENDER_EDITOR_DPI"] = "1.25"
        return start(command, *args, **kwargs)

    with patch("editor_test_host.subprocess.Popen", compact):
        return GraphHost(executable, manifest, output, startup_timeout=80)


def reopen(host, folder, shots):
    # A fresh editor process resolves both sources via the saved project index.
    open_panel(host, "animator-graph", "animator.overflow")
    shots.append("reopened/" + capture(host, "animator-docked"))
    host.click("animator.empty", offset=[115, 20])
    host.click("animator.existing.0")
    restored = host.edit("animator.describe")
    assert restored["node"] == "mesh-51" and restored["graph"] == json.loads((folder / "Motion.azureanim").read_bytes())
    assert "animator.canvas" in host.workspace()["widgets"]
    check_strip(host, "animator", dpi=1.25)
    shots.append("reopened/" + clean_capture(host, "animator-compact"))
    open_panel(host, "material-graph", "mg.overflow")
    shots.append("reopened/" + capture(host, "shader-docked"))
    host.click("mg.empty", offset=[75, 20])
    host.click("mg.existing.0")
    graph = host.edit("mg.describe")
    source = json.loads((folder / "Graph.azmatgraph").read_bytes())
    assert graph["asset"] == source["asset"] and graph["graph"] == source["graph"]
    assert "mg.canvas" in host.workspace()["widgets"]
    check_strip(host, "mg", dpi=1.25)
    shots.append("reopened/" + clean_capture(host, "shader-compact"))
    # Play must load the paired file from the saved scene, independently of
    # the original editor session. The component's explicit start takes priority.
    host.click("play")
    live = wait_for(host, lambda w: w["animatorGraph"]["live"])["animatorGraph"]
    assert live["node"] == "mesh-51" and live["clocks"][0]["state"] == "Idle", live
    host.click("stop")
    assert not host.workspace()["animatorGraph"]["live"]
    assert (folder / "Motion.azureanim.json").read_bytes() == (folder / "Motion.azureanim").read_bytes()
    assert not host.workspace()["uiErrors"]


def exercise(executable, root):
    _, manifest = project(root, ["animator_graph", "material-graph"])
    folder = manifest.parent / "assets"
    level = folder / "scene.azurelevel"
    scene = json.loads(level.read_bytes())
    actor = next(n for n in scene["nodes"] if n["id"] == "mesh-51")
    del actor["components"]["azure.animator"]
    level.write_text(json.dumps(scene), encoding="utf-8")
    shots = []
    with GraphHost(executable, manifest, root, startup_timeout=80) as host:
        count = host.workspace()["nodeCount"]
        groups = host.edit("plugin.describe")["windowGroups"]
        assert "animator-graph" in groups["Animation"] and "material-graph" in groups["Rendering"]
        animator(host, folder, shots)
        shader(host, folder, shots)
        assert host.workspace()["nodeCount"] == count
        assert not host.workspace()["uiErrors"]
    with compact_host(executable, manifest, root / "reopened") as host:
        reopen(host, folder, shots)
    report(root, dict(animator=True, shaderGraph=True, inspector=True, doubleClick=True, attachUndo=True,
                      contextMenus=True, frameAll=True, zoomPlacement=True, deleteKey=True, ping=True,
                      reopen=True, pairedPlayback=True, compactDpi=1.25, captures=shots))


if __name__ == "__main__":
    exercise(*arguments())
