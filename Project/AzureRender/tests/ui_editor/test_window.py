"""Driven through production editor commands and replayed window input."""
import argparse
import ctypes
import hashlib
import json
from pathlib import Path
import shutil
import sys
import uuid

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "python"))
import engine_paths
from editor_test_host import EditorWindow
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


def toolbar(host, panel, prefix, names):
    state = host.workspace()
    controls = state["widgets"]
    x, y, width, height = controls[prefix + ".toolbar"]
    left, top, w, h = controls["panelrect." + panel]
    assert left <= x and x + width <= left + w + 1 and top <= y < y + height <= top + h
    assert abs(height - 28 * state["dpi"]) <= 1, (panel, height)
    row = [controls[prefix + "." + name] for name in names]
    assert all(y <= t and t + dh <= y + height and dw > 0 and dh > 0 for _, t, dw, dh in row), row
    assert all(a[0] + a[2] <= b[0] and abs(a[1] - b[1]) <= 1 for a, b in zip(row, row[1:])), row
    assert abs(row[-1][0] + row[-1][2] - x - width) <= 2, (x, width, row)
    if prefix == "ui":
        save = controls["ui.save"]
        assert save[1] + save[3] <= y <= save[1] + 2 * save[3], (save, row)
        assert not any("ui." + name in controls for name in ("up", "down", "delete", "revert", "open", "new"))
    return row


def inspector_fields(host, names):
    controls = widgets(host)
    fields = []
    for name in names:
        left, top, w, h = controls["ui.label." + name]
        x, y, width, height = controls["ui." + name]
        ratio = (x - left) / (x + width - left)
        assert left + w <= x + 1 and y < top + h and top < y + height, (name, controls["ui." + name])
        assert .28 <= ratio <= .37, (name, ratio)
        fields.append((x, width))
    assert all(abs(x - fields[0][0]) <= 1 and abs(w - fields[0][1]) <= 1 for x, w in fields), fields


def menu(host, target):
    click(host, "ui.overflow")
    assert {"ui.new", "ui.open", "ui.revert", "ui.up", "ui.down", "ui.nest", "ui.unnest",
            "ui.duplicate", "ui.delete"} <= widgets(host).keys()
    click(host, "ui." + target)


def canvas_option(host, target):
    controls = widgets(host)
    if target.startswith("ui.size.") and "ui.size" in controls:
        click(host, "ui.size")
    elif target not in controls:
        click(host, "ui.inspector.overflow")
    click(host, target)


def reopen_saved(host, path):
    # Saving can trigger the project asset watcher between the version query
    # and the open request. Only repeat an explicitly rejected, clean reload.
    for attempt in range(3):
        host.frames(8)
        saved = host.edit("ui.describe")
        assert saved["document"] == path and not saved["dirty"], saved
        try:
            return host.edit("ui.open", document=path)
        except AssertionError as error:
            if "StaleVersion" not in str(error) or attempt == 2:
                raise


def capture(host, label, *, held=False):
    shot = screenshot(host, "ui-" + label + "-" + uuid.uuid4().hex[:8], keep_pointer=held)
    return dict(image=shot.name, sha256=hashlib.sha256(shot.read_bytes()).hexdigest())


def empty_builder(host, secondary=False):
    click(host, "tab.ui-hierarchy")
    assert not host.edit("ui.describe")["loaded"]
    shot = capture(host, "empty")
    panels = host.workspace()["panels"]
    assert panels["ui-hierarchy"]["rect"] == panels["viewport"]["rect"]
    controls = widgets(host)
    x, y, w, h = controls["ui.empty"]
    for name in ("ui.empty.create", "ui.empty.open"):
        left, top, width, height = controls[name]
        assert x <= left < left + width <= x + w + 1 and y <= top < top + height <= y + h + 1
    click(host, "ui.empty.open" if secondary else "ui.empty.create")
    return shot


def save_from_canvas(host):
    # Scene owns the interactive preview. Save belongs to its sibling Builder tab.
    assert {"ui.canvas", "viewport.image"} <= widgets(host).keys()
    click(host, "tab.ui-hierarchy")
    click(host, "ui.save")
    assert not host.edit("ui.describe")["dirty"]
    click(host, "tab.viewport")
    assert {"ui.canvas", "viewport.image"} <= widgets(host).keys()


def builder(host, project):
    for panel in ("ui-palette", "ui-inspector"):
        click(host, "tab."+panel)
        assert "ui.empty."+panel in widgets(host)
    click(host, "tab.viewport")
    click(host, "tab.inspector")
    host.edit("node.create", id="canvas")
    shots = [empty_builder(host)]
    fresh = host.edit("ui.describe")
    assert fresh["node"] == "canvas" and fresh["asset"] and not fresh["dirty"], fresh
    source = project.parent / fresh["document"].replace(":/", "/")
    assert source.is_file() and source.with_suffix(".rml.azmeta").is_file()
    host.edit("document.save")
    saved = json.loads((project.parent / "assets/scene.azurelevel").read_bytes())
    node = next(n for n in saved["nodes"] if n["id"] == "canvas")
    assert node["components"]["azure.game-ui"]["data"]["asset"] == fresh["asset"]
    click(host, "tab.ui-hierarchy")
    host.click("ui.hierarchy.empty", button="right")
    click(host, "ui.context.add")
    shots.append(capture(host, "context"))
    click(host, "ui.context.add.button")
    inserted = host.edit("ui.describe")
    assert inserted["id"] == "button-1" and inserted["dirty"]
    host.click("ui.node."+str(inserted["key"]), button="right")
    click(host, "ui.context.duplicate")
    duplicate = host.edit("ui.describe")
    assert duplicate["id"] and duplicate["id"] != inserted["id"]
    assert len(duplicate["nodes"]) == len(inserted["nodes"]) + 1
    host.click("ui.hierarchy.empty", button="right")
    click(host, "ui.context.delete")
    assert host.edit("ui.describe")["nodes"] == inserted["nodes"]
    click(host, "ui.undo")
    assert host.edit("ui.describe")["nodes"] == duplicate["nodes"]
    click(host, "ui.redo")
    click(host, "ui.save")
    assert not host.edit("ui.describe")["dirty"] and b"button-1" in source.read_bytes()
    toolbar(host, "ui-hierarchy", "ui", ("insert", "undo", "redo", "overflow"))
    shots.append(capture(host, "bound"))
    width = widgets(host)["ui.save"][2]
    host.click("ui.save", offset=[-width-5, 0])
    assert host.workspace()["contentNavigation"]["selected"] == [fresh["asset"]]
    host.edit("node.select", id="cube")
    host.frames()
    assert host.workspace()["activeSelection"] == "cube"
    controls = widgets(host)
    # The two leading fields of the shared binding bar have equal width.
    x, _, w, _ = controls["ui.save"]
    left = controls["panelrect.ui-hierarchy"][0]
    bound_to = left + .75 * (x - left - w)
    host.click("ui.save", offset=[bound_to - x - w / 2, 0])
    assert host.workspace()["activeSelection"] == "canvas"
    host.edit("ui.open", document="assets:/hud.rml")
    host.frames()
    if "component.open.azure.game-ui" not in widgets(host):
        click(host, "tab.inspector")
    click(host, "component.open.azure.game-ui")
    opened = host.edit("ui.describe")
    assert opened["asset"] == fresh["asset"] and opened["nodes"] == inserted["nodes"]
    click(host, "ui.insert")
    click(host, "ui.insert.text")
    pending = host.edit("ui.describe")
    assert pending["dirty"] and len(pending["nodes"]) == len(opened["nodes"]) + 1
    menu(host, "revert")
    click(host, "ui.cancel")
    assert host.edit("ui.describe")["nodes"] == pending["nodes"]
    menu(host, "revert")
    click(host, "ui.discard")
    restored = host.edit("ui.describe")
    assert not restored["dirty"] and restored["nodes"] == opened["nodes"]
    menu(host, "open")
    click(host, "ui.document.assets:/hud.rml")
    assert host.edit("ui.describe")["document"] == "assets:/hud.rml"
    return dict(captures=shots, asset=opened["asset"], node=opened["node"], inspector=True, ping=True,
                selectObject=True, insert=True, cancel=True, revert=True, open=True)


def picker(host, project):
    shots = [empty_builder(host, secondary=True)]
    choices = [k for k in widgets(host) if k.startswith("ui.document.")]
    assert choices == ["ui.document.assets:/hud.rml"], choices
    shots.append(capture(host, "picker"))
    click(host, choices[0])
    opened = host.edit("ui.describe")
    assert opened["document"] == "assets:/hud.rml" and opened["node"] == "hud"

    assets = project.parent / "assets"
    created = {}
    for kind, suffix in (("ui-document", ".rml"), ("audio-mixer-preset", ".azuremix")):
        before = set(assets.glob("*"+suffix))
        click(host, "menu.Assets")
        click(host, "menu.assets.new")
        shots.append(capture(host, kind+"-menu"))
        click(host, "asset.new."+kind)
        source, = set(assets.glob("*"+suffix)) - before
        identity = json.loads(source.with_suffix(suffix+".azmeta").read_bytes())["id"]
        assert host.workspace()["contentNavigation"]["selected"] == [identity]
        for _ in range(2):
            host.call("input", event=dict(action="click", target="asset."+identity))
            host.frames(3)
        host.frames()
        created[kind] = "assets:/"+source.name
        if kind == "ui-document":
            doc = host.edit("ui.describe")
            assert doc["asset"] == identity and not doc["node"] and doc["document"] == created[kind], doc
            click(host, "ui.attach")
            assert host.edit("ui.describe")["node"]
        else:
            mix = host.edit("mixer.describe")
            assert mix["preset"] == created[kind] and not mix["dirty"], mix
            assert {"audio.save", "audio.overflow"} <= widgets(host).keys()
            assert "audio.path" not in widgets(host) and "audio.preset" not in widgets(host)
            shots.append(capture(host, "preset"))
            click(host, "audio.overflow")
            assert "audio.preset" in widgets(host) and "audio.path" not in widgets(host)
            click(host, "audio.preset")
            click(host, "audio.preset." + created[kind])
            assert host.edit("mixer.describe")["preset"] == created[kind]
    return dict(captures=shots, created=created, doubleClick=True, attached=True)


def compact(host, project):
    # Keep the requested client area in physical pixels on scaled desktops.
    ctypes.WinDLL("user32").SetProcessDPIAware()
    window = EditorWindow(host.process.pid)
    assert window.find() and window.resize(1100, 720)
    host.frames(16)
    assert tuple(window.extent()) == (1100, 720), window.extent()
    host.edit("node.create", id="canvas")
    shots = [empty_builder(host)]
    doc = host.edit("ui.describe")
    assert doc["node"] == "canvas" and doc["asset"]
    toolbar(host, "ui-hierarchy", "ui", ("insert", "undo", "redo", "overflow"))
    shots.append(capture(host, "compact-document"))
    open_plugin_panel(host, "audio-mixer")
    host.frames()
    controls = widgets(host)
    shots.append(capture(host, "compact-mixer"))
    assert "audio.BGM.quick" in controls and "audio.guide" in controls, (
        host.workspace()["panels"]["audio-mixer"], sorted(k for k in controls if k.startswith("audio.")))
    host.click("audio.BGM.quick", button="right")
    shots.append(capture(host, "compact-bus"))
    click(host, "audio.BGM.context.mute")
    assert host.edit("mixer.describe")["buses"]["BGM"]["muted"]
    host.click("audio.BGM.quick", button="right")
    click(host, "audio.BGM.context.reset")
    assert not host.edit("mixer.describe")["buses"]["BGM"]["muted"]
    # No project audio. A scene source is useful but test playback is disabled.
    host.click("audio.guide", offset=[52, 18])
    assert not host.edit("mixer.describe")["voices"]
    host.click("audio.guide", offset=[-50, 18])
    assert host.edit("mixer.describe")["routedSources"] == 0
    shots.append(capture(host, "compact-no-clips"))
    open_plugin_panel(host, "vfx-editor")
    assert host.edit("vfx.describe")["canAttach"]
    shots.append(capture(host, "compact-attach"))
    click(host, "vfx.attach")
    host.frames(14)
    playing = host.edit("vfx.describe")
    assert playing["node"] == "canvas" and playing["playing"] and playing["asset"]
    assert "viewport.image" in widgets(host) and "vfx.pause" in widgets(host)
    shots.append(capture(host, "compact-preview"))
    click(host, "vfx.save")
    data = json.loads((project.parent / "assets/scene.azurelevel").read_bytes())
    components = next(n for n in data["nodes"] if n["id"] == "canvas")["components"]
    assert components["azure.game-ui"]["data"]["asset"] == doc["asset"]
    assert components["azure.audio-mix"]["data"]["meter"] and "azure.particle-emitter" in components
    audio = components["azure.audio-source"]["data"]
    assert not audio["asset"] and not audio["autoplay"]
    return dict(captures=shots, size=window.extent(), components=sorted(components), previewVisible=True)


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
    toolbar(host, "ui-hierarchy", "ui", ("insert", "undo", "redo", "overflow"))
    menu(host, "up")
    menu(host, "unnest")
    moved = host.edit("ui.describe")
    assert moved["nodes"][0]["children"][-1] == moved["key"]
    click(host, "ui.overflow")
    popup = capture(host, "hierarchy-menu")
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
    host.edit("ui.select", id="health")
    click(host, "tab.ui-inspector")
    click(host, "tab.ui-hierarchy")
    toolbar(host, "ui-hierarchy", "ui", ("insert", "undo", "redo", "overflow"))
    toolbar(host, "ui-inspector", "ui.inspector", ("overflow",))
    inspector_fields(host, ("attr.id", "attr.class", "attr.data-bind", "opacity"))
    return dict(capture=capture(host, "hierarchy"), popup=popup, originalNodes=len(state["nodes"]),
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
    toolbar(host, "ui-inspector", "ui.inspector", ("overflow",))
    inspector_fields(host, ("rect.X", "rect.Y", "rect.W", "rect.H", "attr.id", "attr.class", "attr.data-bind", "opacity"))
    assert "ui.guides" not in controls and "ui.anchor.center" not in controls and "ui.size.9:16" not in controls
    canvas_option(host, "ui.guides")
    assert not measure(host)["guides"]
    canvas_option(host, "ui.guides")
    assert measure(host)["guides"]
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
    click(host, "ui.anchor")
    click(host, "ui.anchor.center")
    assert measure(host)["bounds"] == [528, 346, 224, 28]
    canvas_option(host, "ui.size.9:16")
    assert measure(host)["bounds"] == [248, 626, 224, 28]
    portrait = capture(host, "portrait")
    canvas_option(host, "ui.size.16:10")
    assert measure(host)["bounds"] == [528, 386, 224, 28]
    canvas_option(host, "ui.size.16:9")
    host.edit("history.undo")
    host.frames()
    assert not host.edit("ui.describe")["dirty"]
    cancelled = drag(host, "ui.selection", [78, 36], cancel=True, check_snap=True)
    assert not host.edit("ui.describe")["dirty"]
    moved = drag(host, "ui.selection", [78, 36], check_snap=True)
    canvas_option(host, "ui.snap")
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
    save_from_canvas(host)
    reopen_saved(host, "assets:/hud.rml")
    host.edit("ui.select", id="health")
    final = measure(host)
    assert final["bounds"] == resized["end"]
    return dict(cancelled=cancelled, moved=moved, resized=resized, portrait=portrait,
                binding="progress", opacity=opacity, final=final)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    cases = {"hierarchy": hierarchy, "layout": layout, "builder": builder, "picker": picker,
             "compact": compact}
    parser.add_argument("--case", choices=cases, default="hierarchy")
    args = parser.parse_args()
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    project = fixture(output)
    if args.case in ("builder", "picker", "compact"):
        config = json.loads(project.read_bytes())
        config["plugins"] = ["ui-editor", "audio-mixer"]
        if args.case == "compact":
            config["plugins"].append("vfx-editor")
        project.write_text(json.dumps(config), encoding="utf-8")
    with StudioHost(args.executable.resolve(), project, output, startup_timeout=80) as host:
        receipt = cases[args.case](host, project)
        assert not host.workspace()["uiErrors"]
    (output / "result.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print(args.case, {k: v for k, v in receipt.items() if k != "final"})


if __name__ == "__main__":
    main()
