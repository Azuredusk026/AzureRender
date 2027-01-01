"""Driven through production editor commands and replayed window input."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import uuid

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "python"))
import engine_paths
from studio_window_menu import StudioHost, open_plugin_panel
from test_editor_publish_receipt import screenshot
from PIL import Image


def fixture(output, name="hud", *, enabled=True):
    root = output / (name if enabled else "off")
    shutil.copytree(HERE / "fixtures" / name, root, ignore=shutil.ignore_patterns(".azure"))
    file = root / "project.azureproject"
    if not enabled:
        config = json.loads(file.read_bytes())
        config["plugins"] = [dict(id="ui-editor", enabled=False)]
        file.write_text(json.dumps(config), encoding="utf-8")
    return file


def widgets(host):
    state = host.workspace()
    assert not state["uiErrors"], state["uiErrors"]
    return state["widgets"]


def click(host, target):
    # UI Toolkit windows are closed in the default four-region layout.
    if target.startswith("tab.ui-") and not host.workspace()["panels"][target[4:]]["open"]:
        open_plugin_panel(host, target[4:])
    controls = widgets(host)
    assert target in controls, (target, sorted(k for k in controls if "ui." in k or k.startswith("tab.")))
    host.click(target)


def capture(host, label, *, held=False):
    shot = screenshot(host, "ui-" + label + "-" + uuid.uuid4().hex[:8], keep_pointer=held)
    return dict(image=shot.name, sha256=hashlib.sha256(shot.read_bytes()).hexdigest())


def hierarchy(host, project):
    path = project.parent / "assets/hud.rml"
    before = path.read_bytes()
    assert "ui-editor" in host.workspace()["plugins"]
    click(host, "tab.ui-hierarchy")
    state = host.edit("ui.describe")
    assert state["loaded"] and not state["dirty"], state
    group = next(n for n in state["nodes"] if n["attributes"].get("id") == "popup")
    click(host, "ui.node." + str(group["key"]))
    click(host, "tab.ui-palette")
    click(host, "ui.add.button")
    new = host.edit("ui.describe")
    assert new["dirty"] and new["id"] == "button-1" and path.read_bytes() == before, new
    child = next(n for n in new["nodes"] if n["key"] == new["key"])
    assert child["parent"] == group["key"]
    click(host, "tab.ui-hierarchy")
    click(host, "ui.up")
    click(host, "ui.unnest")
    moved = host.edit("ui.describe")
    assert moved["nodes"][0]["children"][-1] == moved["key"]
    controls = widgets(host)
    x, _, width, _ = controls["panelrect.ui-hierarchy"]
    for item in ("ui.delete", "ui.undo", "ui.redo"):
        left, _, w, _ = controls[item]
        assert x <= left and left + w <= x + width, (item, controls[item], x, width)
    click(host, "ui.delete")
    assert host.edit("ui.describe")["nodes"] == state["nodes"]
    click(host, "ui.undo")
    assert host.edit("ui.describe")["nodes"] == moved["nodes"]
    click(host, "ui.redo")
    assert host.edit("ui.describe")["nodes"] == state["nodes"]
    for _ in range(4):
        host.edit("history.undo")
    assert not host.edit("ui.describe")["dirty"] and path.read_bytes() == before
    host.frames()
    return dict(capture=capture(host, "hierarchy"), originalNodes=len(state["nodes"]),
                inserted=child["attributes"]["id"], undoToClean=True)


def center(rect):
    return [rect[i] + rect[i + 2] * .5 for i in range(2)]


def measure(host):
    value = host.edit("ui.measure")
    assert not value["error"] and value["meshes"] > 4, {k: v for k, v in value.items() if k != "nodes"}
    return value


def enter(host, target, text):
    click(host, target)
    for down in (True, False):
        host.call("input", event=dict(action="key", key="A", down=down, ctrl=down))
        host.frames(2)
    host.call("input", event=dict(action="text", text=text))
    host.frames(2)
    for down in (True, False):
        host.call("input", event=dict(action="key", key="Enter", down=down))
        host.frames(2)


def drag(host, widget, delta, *, cancel=False, check_snap=False):
    controls = widgets(host)
    assert widget in controls, [k for k in controls if k.startswith("ui.")]
    canvas = controls["ui.canvas"]
    cx, cy = center(controls["viewport.image"])
    x, y = center(controls[widget])
    before = measure(host)
    scale = canvas[2] / before["width"]

    def mouse(t, down):
        offset = [x - cx + t * scale * delta[0], y - cy + t * scale * delta[1]]
        host.call("input", event=dict(action="mouse", target="viewport.image", offset=offset, down=down))
        host.frames(3)

    mouse(0, False)
    mouse(0, True)
    mouse(.5, True)
    mouse(1, True)
    held = measure(host)
    assert held["dragging"] and held["generation"] == before["generation"], (
        widget, before["bounds"], {k: v for k, v in held.items() if k != "nodes"})
    assert held["bounds"] != before["bounds"]
    if check_snap:
        assert held.get("guideX") == 172 and held.get("guideY") == 146, held
        assert held["bounds"] == [172, 118, 224, 28], held["bounds"]
    shot = capture(host, "snap" if check_snap else "resize", held=True)
    if check_snap:
        sx, sy, sw, sh = widgets(host)["ui.selection"]
        with Image.open(host.output / shot["image"]) as image:
            sample = [image.getpixel((round(sx + sw * t), round(sy + sh / 2)))[:3] for t in (.25, .875)]
        assert sample == [(254, 65, 99), (84, 29, 56)], sample
        shot["health"] = sample
    if cancel:
        for down in (True, False):
            host.call("input", event=dict(action="key", key="Escape", down=down))
            host.frames(2)
    mouse(1, False)
    after = measure(host)
    assert not after["dragging"] and after["bounds"] == (before if cancel else held)["bounds"]
    assert after["generation"] == before["generation"] + (0 if cancel else 1)
    return dict(start=before["bounds"], held=held["bounds"], end=after["bounds"], capture=shot)


def layout(host, project):
    original = (project.parent / "assets/hud.rml").read_bytes()
    host.edit("ui.select", id="health")
    host.frames()
    click(host, "tab.ui-hierarchy")
    click(host, "tab.ui-palette")
    click(host, "tab.ui-inspector")
    click(host, "tab.viewport")
    assert measure(host)["bounds"] == [96, 80, 224, 28]
    controls = widgets(host)
    assert all(f"ui.handle.{i}" in controls for i in range(8)), sorted(k for k in controls if k.startswith("ui."))
    enter(host, "ui.attr.data-bind", "progress")
    bound = host.edit("ui.describe")
    assert next(n for n in bound["nodes"] if n["key"] == bound["key"])["attributes"]["data-bind"] == "progress"
    click(host, "ui.opacity")
    opacity = float(host.edit("ui.describe")["styles"]["opacity"])
    assert .45 <= opacity <= .55
    for _ in range(2):
        host.edit("history.undo")
    host.frames()
    assert not host.edit("ui.describe")["dirty"]
    click(host, "mode.Hand")  # Keep the scene transform gizmo off the portrait selection.
    click(host, "ui.anchor.center")
    assert measure(host)["bounds"] == [528, 346, 224, 28]
    click(host, "ui.size.9:16")
    assert measure(host)["bounds"] == [248, 626, 224, 28]
    portrait = capture(host, "portrait")
    click(host, "ui.size.16:10")
    assert measure(host)["bounds"] == [528, 386, 224, 28]
    click(host, "ui.size.16:9")
    host.edit("history.undo")
    host.frames()
    assert not host.edit("ui.describe")["dirty"]
    cancelled = drag(host, "ui.selection", [78, 36], cancel=True, check_snap=True)
    assert not host.edit("ui.describe")["dirty"]
    moved = drag(host, "ui.selection", [78, 36], check_snap=True)
    click(host, "ui.snap")
    resized = drag(host, "ui.handle.4", [54, 18])
    assert resized["end"][:2] == [172, 118]
    assert abs(resized["end"][2] - 278) <= 1 and abs(resized["end"][3] - 46) <= 1
    host.edit("history.undo")
    assert measure(host)["bounds"] == moved["end"]
    host.edit("history.redo")
    assert measure(host)["bounds"] == resized["end"]
    assert original == (project.parent / "assets/hud.rml").read_bytes()
    host.edit("ui.patch", attributes={"class": "bar"}, styles={"border-radius": "5px"})
    host.frames()
    host.edit("history.undo")
    click(host, "ui.save")
    assert not host.edit("ui.describe")["dirty"]
    host.edit("ui.open", document="assets:/hud.rml")
    host.edit("ui.select", id="health")
    final = measure(host)
    assert final["bounds"] == resized["end"]
    return dict(cancelled=cancelled, moved=moved, resized=resized, portrait=portrait,
                binding="progress", opacity=opacity, final=final)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--case", choices=["hierarchy", "layout"], default="hierarchy")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    project = fixture(output)
    with StudioHost(args.executable.resolve(), project, output, startup_timeout=80) as host:
        receipt = (hierarchy if args.case == "hierarchy" else layout)(host, project)
        assert not host.workspace()["uiErrors"]
    (output / "result.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print(args.case, {k: v for k, v in receipt.items() if k != "final"})


if __name__ == "__main__":
    main()
