"""Replay the VFX panel in the native window and measure the rendered scene."""
import argparse
import json
import os
from pathlib import Path
import sys
from PIL import Image, ImageChops

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tests/python"))
import engine_paths
from editor_test_host import EditorHost
from studio_window_menu import open_plugin_panel
from test_editor_publish_receipt import screenshot


def fixture(folder, enabled):
    assets = folder / "assets"
    assets.mkdir(parents=True)
    file = folder / "project.azureproject"
    file.write_text(json.dumps(dict(schemaVersion=1, id="30db5015-4e13-411b-b0e0-4c5a4e777e71",
        name="Pool", mounts=[dict(name="assets", path="assets")], startupScene="assets:/scene.azurelevel",
        plugins=[dict(id="vfx-editor", enabled=enabled)],
        runtime=dict(schemaVersion=1, systems=[], input=dict(inspect=[], accept=[])))), encoding="utf-8")
    camera = {"azure.transform":dict(type="azure.transform", version=1, data=dict(translation=[0, .5, 5])),
              "azure.camera":dict(type="azure.camera", version=2, data=dict(fieldOfView=40))}
    level = dict(schemaVersion=1, id="pool", sceneType="sample",
                 renderSettings=dict(antiAliasing=0, bloomEnabled=False),
                 resources=[dict(id="cube", asset="engine:/assets_public/scene_inspector/assets/cube.gltf")],
                 nodes=[dict(id="camera", components=camera), dict(id="block", resourceId="cube", components={
                      "azure.transform":dict(type="azure.transform", version=1,
                                             data=dict(translation=[-2,0,0], scale=[.12]*3))})])
    (assets / "scene.azurelevel").write_text(json.dumps(level), encoding="utf-8")
    return file


def inspect(host, active):
    state = host.workspace()
    assert not state["uiErrors"], state["uiErrors"]
    assert state["plugins"] == (["vfx-editor"] if active else [])
    assert ("vfxEditor" in state) == ("vfx-editor" in state["panels"]) == active
    commands = [e["id"] for e in host.call("describe")["edits"] if e["id"].startswith("vfx.")]
    assert bool(commands) == active
    assert any(e["category"] == "vfx-emitter" for e in host.edit("viewport.overlays")) == active
    if not active:
        assert not any(k.startswith("vfx.") for k in state["widgets"])
    return state


def drag(host, anchor, key, dx, dy):
    widgets = host.workspace()["widgets"]
    def center(target):
        x, y, w, h = widgets[target]
        return x+w/2, y+h/2
    x0, y0 = center(anchor)
    x, y = center(key)
    for t, down in ((0, False), (0, True), (.5, True), (1, True), (1, False)):
        host.call("input", event=dict(action="mouse", target=anchor, down=down,
                                     offset=[x-x0+dx*t, y-y0+dy*t]))
        host.frames(3)


def pixels(host, name):
    host.click("tab.viewport")
    x, y, w, h = host.workspace()["widgets"]["viewport.image"]
    shot = screenshot(host, name, keep_pointer=True)
    host.click("tab.vfx-editor")
    with Image.open(shot) as image:
        return image.convert("RGB").crop((round(x+80), round(y+80), round(x+w-80), round(y+h-80)))


def difference(a, b):
    changed = ImageChops.difference(a, b).convert("L").histogram()
    return sum(changed[12:])


def overflow(host, name, *, capture=False):
    assert "vfx." + name not in host.workspace()["widgets"]
    host.click("vfx.overflow")
    controls = host.workspace()["widgets"]
    assert {"vfx.undo", "vfx.redo", "vfx.select"} <= controls.keys()
    if capture:
        assert {"vfx.create", "vfx.release"} <= controls.keys()
        screenshot(host, "emitter-menu")
    host.click("vfx." + name)


def playback_toolbar(state):
    controls = state["widgets"]
    x, y, w, h = controls["vfx.toolbar"]
    left, top, width, height = controls["panelrect.vfx-editor"]
    assert left <= x and x + w <= left + width + 1 and top <= y < y + h <= top + height
    assert abs(h - 28 * state["dpi"]) <= 1, (x, y, w, h)
    row = [controls["vfx." + key] for key in ("pause", "step", "reset", "seek", "overflow")]
    assert all(y <= t and t + dh <= y + h and dw > 0 and dh > 0 for _, t, dw, dh in row), row
    assert all(a[0] + a[2] <= b[0] and abs(a[1] - b[1]) <= 1 for a, b in zip(row, row[1:])), row
    save = controls["vfx.save"]
    assert save[1] + save[3] <= y <= save[1] + 2 * save[3], (save, row)
    assert abs(row[-1][0] + row[-1][2] - x - w) <= 2, (x, w, row)
    assert not any("vfx." + name in controls for name in ("undo", "redo", "create", "select", "release"))


def fields(host, *names):
    controls = host.workspace()["widgets"]
    positions = []
    for name in names:
        left, top, w, h = controls["vfx.label." + name]
        x, y, width, height = controls["vfx." + name]
        ratio = (x - left) / (x + width - left)
        assert left + w <= x + 1 and y < top + h and top < y + height, (name, controls["vfx." + name])
        assert .28 <= ratio <= .37, (name, ratio)
        positions.append(x)
    assert max(positions) - min(positions) <= 1, positions


def exercise(host):
    state = inspect(host, True)
    host.click("mode.Hand")
    host.edit("viewport.camera-preview", node="camera")
    if not state["panels"]["vfx-editor"]["open"]:
        open_plugin_panel(host, "vfx-editor")
    else:
        host.click("tab.vfx-editor")
    host.edit("node.select", id="block")
    host.frames()
    blocked = host.edit("vfx.describe")
    assert not blocked["canAttach"] and blocked["attachIssue"]
    host.click("vfx.attach")
    assert "node" not in host.edit("vfx.describe")
    host.edit("node.select", indices=[])
    host.frames()
    assert not host.edit("vfx.describe")["canAttach"]
    host.click("vfx.attach")
    screenshot(host, "emitter-empty", keep_pointer=True)
    host.edit("node.create", id="target")
    host.frames()
    assert host.edit("vfx.describe")["canAttach"]
    host.click("vfx.attach")
    host.frames(8)
    attached = host.edit("vfx.describe")
    assert attached["node"] == "target" and attached["asset"] and attached["playing"] and attached["dirty"]
    assert attached["reference"].endswith(".gltf")
    overflow(host, "undo")
    assert host.edit("vfx.describe")["canAttach"]
    overflow(host, "undo")
    host.frames()
    host.click("vfx.create")
    host.frames(18)
    created = host.edit("vfx.describe")
    assert created["capacity"] == 24 and created["playing"] and created["asset"] == attached["asset"], created
    visible = host.workspace()
    assert "viewport.image" in visible["widgets"] and visible["panels"]["viewport"]["selected"]
    playback_toolbar(visible)
    fields(host, "rate", "lifetime", "lifetimeMin", "origin", "extent")
    screenshot(host, "emitter-bound")
    host.click("vfx.pause")
    overflow(host, "select", capture=True)
    host.click("vfx.emitter." + created["node"])
    assert host.edit("vfx.describe")["node"] == created["node"]
    bar = host.workspace()["widgets"]["vfx.save"]
    host.click("vfx.save", offset=[-bar[2]-5, 0])
    assert host.workspace()["contentNavigation"]["selected"] == [created["asset"]]
    if "component.open.azure.particle-emitter" not in host.workspace()["widgets"]:
        host.click("tab.inspector")
    host.click("component.open.azure.particle-emitter")
    assert host.workspace()["panels"]["vfx-editor"]["selected"]
    assert host.edit("vfx.describe")["asset"] == created["asset"]
    t = host.edit("vfx.describe")["seconds"]
    host.frames(8)
    assert host.edit("vfx.describe")["seconds"] == t
    host.click("vfx.step")
    assert abs(host.edit("vfx.describe")["seconds"] - t - 1/60) < 1e-6
    host.click("vfx.reset")
    assert host.edit("vfx.describe")["seconds"] == 0
    overflow(host, "release")
    released = host.edit("vfx.describe")
    assert not released["playing"] and not released["target"] and released["seconds"] == 0
    host.click("vfx.play")
    host.frames(12)
    host.click("vfx.pause")
    assert host.edit("vfx.describe")["seconds"] > 0
    drag(host, "vfx.rate", "vfx.rate", 32, 0)
    rate = host.edit("vfx.describe")["fields"]["rate"]
    assert rate > 12, rate
    overflow(host, "undo")
    assert host.edit("vfx.describe")["fields"]["rate"] == 12
    overflow(host, "redo")
    assert host.edit("vfx.describe")["fields"]["rate"] == rate
    host.edit("vfx.preview", action="seek", seconds=.65)
    host.frames(8)
    box = pixels(host, "box")
    host.click("vfx.sphere")
    assert host.edit("vfx.describe")["shape"] == "sphere"
    sphere = pixels(host, "sphere")
    gizmo = difference(box, sphere)
    assert gizmo > 100, gizmo
    host.edit("viewport.overlay-policy", category="vfx-emitter", policy="hidden")
    host.frames(5)
    clean = pixels(host, "hidden")
    assert difference(sphere, clean) > 100
    host.click("vfx.tab.pool")
    fields(host, "geometry", "slots", "frames", "texture", "columns", "rows")
    host.click("vfx.tab.timing")
    fields(host, "speed", "delay", "seed", "drag", "noise")
    host.click("vfx.tab.curve")
    fields(host, "key-size", "key-color", "grow", "fadeOut")
    host.click("vfx.insert")
    inserted = host.edit("vfx.describe")["pool"]
    assert len(inserted["keys"]) == 3
    drag(host, "vfx.curve", "vfx.key.1", 15, -21)
    changed = host.edit("vfx.describe")["pool"]
    assert changed["keys"][1]["size"] > inserted["keys"][1]["size"], changed
    overflow(host, "undo")
    assert host.edit("vfx.describe")["pool"] == inserted
    overflow(host, "redo")
    assert host.edit("vfx.describe")["pool"] == changed
    host.frames(24)
    resized = difference(clean, pixels(host, "resized"))
    assert resized > 60, resized
    host.edit("vfx.preview", action="seek", seconds=.45)
    host.frames(32)
    paused = pixels(host, "paused")
    drift = difference(paused, pixels(host, "still"))
    host.edit("vfx.preview", action="step", seconds=.45)
    host.frames(12)
    moved = difference(paused, pixels(host, "stepped"))
    assert moved > max(120, drift*4), (drift, moved)
    host.click("vfx.save")
    expected = host.edit("vfx.describe")
    assert not expected["dirty"] and expected["asset"] != created["asset"]
    host.edit("document.reload")
    host.edit("node.select", id=expected["node"])
    restored = host.edit("vfx.describe")
    assert restored["fields"] == expected["fields"] and restored["pool"] == changed
    assert restored["asset"] == expected["asset"] and restored["reference"] == expected["reference"]
    return dict(node=expected["node"], rate=rate, key=changed["keys"][1], gizmo=gizmo,
                resizedPixels=resized, pausedPixels=drift, steppedPixels=moved, roundTrip=True,
                attach=True, disabledAttach=True, inspector=True, ping=True, previewVisible=True)


def run(executable, root, bare):
    root.mkdir(parents=True, exist_ok=False)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(root)
    on, off = fixture(root/"on", True), fixture(root/"off", False)
    with EditorHost(executable, off if bare else on, root, startup_timeout=80) as host:
        if bare:
            before = inspect(host, False)
            assert "vfx-editor" not in {row["id"] for row in host.edit("package.list")["packages"]}
            host.edit("project.open", path=str(on))
            host.frames(12)
            state = inspect(host, False)
            assert state["project"] == before["project"] and state["document"] == before["document"]
            assert any(f["source"] == "project.open" and f["severity"] == "error" and f not in before["feedback"]
                       for f in state["feedback"]), state["feedback"]
            summary = dict(empty=True, unavailable=True)
        else:
            summary = exercise(host)
            for file, active in ((off, False), (on, True)):
                host.edit("project.open", path=str(file))
                host.frames(14)
                inspect(host, active)
            host.edit("node.select", id=summary["node"])
            assert host.edit("vfx.describe")["pool"]["keys"][1] == summary["key"]
            assert host.edit("vfx.describe")["target"] == ""
            host.frames()
            if host.workspace()["panels"]["vfx-editor"]["open"]:
                host.click("tab.vfx-editor")
            else:
                open_plugin_panel(host, "vfx-editor")
            host.frames()
            reopened = inspect(host, True)
            assert {"viewport.image", "vfx.save", "vfx.play"} <= reopened["widgets"].keys()
            summary["remount"] = True
    (root/"result.json").write_text(json.dumps(summary, indent=2), encoding="utf-8")
    print(json.dumps(summary))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--bare", action="store_true")
    parser.add_argument("--executable", type=Path)
    args = parser.parse_args()
    exe = args.executable or engine_paths.BUILD / ("AzureEditorBare.exe" if args.bare else "AzureRender.exe")
    run(exe.resolve(strict=True), args.output.resolve(), args.bare)
