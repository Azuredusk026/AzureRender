"""Replay viewport layout authoring on the Release editor's swapchain."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil
import tempfile

from PIL import Image

from graph_input import GraphHost, open_panel
from test_editor_publish_receipt import digest, screenshot, seed_pipeline_cache


ROLES = ("dialog", "actors", "choices", "save", "load")


def center(box):
    x, y, w, h = box
    return x + w/2, y + h/2


def exercise(host, project, receipt):
    folder = project / "assets"
    table = folder / "story.azluadata"
    before = table.read_bytes()
    others = [folder / "dialog.rml", folder / "story.azlualibs", *(folder / "chapters").glob("*.azluadata")]
    expected = [digest(p) for p in others]

    def widgets():
        return host.workspace()["widgets"]

    def stage():
        return json.loads(host.query("render.layered2d"))

    def click(target):
        assert target in widgets(), (target, sorted(k for k in widgets() if k.startswith("story.")))
        host.click(target)
        receipt["clicks"].append(target)
        assert not host.workspace()["uiErrors"], host.workspace()["uiErrors"]

    def shot(label):
        # During a gesture the pointer must stay pressed for the entire readback.
        count = host.query("engine.screenshots")
        host.call("screenshot", label=label)
        host.frames()
        assert host.query("engine.screenshots") == count + 1
        path = host.output / f"{label}.png"
        shutil.copyfile(host.output / "captures" / path.name, path)
        receipt["images"][path.name] = digest(path)

    def pixels(label):
        # Compare the live viewport only. The inspector retains the pointer
        # highlight during the gesture and history changes the menu state.
        x, y, width, height = map(round, receipt["viewport"])
        with Image.open(host.output / (label + ".png")) as capture:
            assert 0 <= x < x + width <= capture.width and 0 <= y < y + height <= capture.height
            return capture.convert("RGB").crop((x, y, x + width, y + height)).tobytes()

    def boxes():
        return json.loads(table.read_bytes())["value"]["skin"]["layout"]["boxes"]

    def history(action, snapshot):
        click("menu.Edit")
        click("menu." + action)
        assert table.read_bytes() == snapshot and stage()["uiPreview"]
        # After the menu closes the pointer can hover a transform tool. Keep
        # its tooltip clear for exact comparisons of the complete viewport.
        host.call("input", event=dict(action="mouse", target="menu.Help", down=False, offset=[140, 0]))
        host.frames(3)

    def drag(role, dx, dy, handle=None, label="", cancel=False):
        prefix = "story.layout."
        click(prefix + "element")
        click(prefix + "select." + role)
        scene = widgets()
        name = prefix + ("box." + role if handle is None else "handle." + str(handle))
        x, y = center(scene[name])
        cx, cy = center(scene["viewport.image"])
        old = scene[prefix + "box." + role]
        start = [x - cx, y - cy]
        end = [x - cx + dx, y - cy + dy]
        sample = dict(role=role, handle=handle, start=start, end=end, original=old, cancel=cancel)
        receipt["drags"].append(sample)
        print("drag", role, handle, start, end, flush=True)

        def mouse(point, pressed):
            host.call("input", event=dict(action="mouse", target="viewport.image", offset=point, down=pressed))
            host.frames(3)

        original, pose = table.read_bytes(), stage()["poses"]
        mouse(start, False)
        mouse(start, True)
        mouse(end, True)
        if label:
            shot(label + "-held")
        draft = widgets()[prefix + "box." + role]
        sample["held"] = draft
        assert table.read_bytes() == original and draft != old, sample
        preview = stage()["poses"]
        assert (preview != pose) == (role == "actors"), (preview, pose)
        if cancel:
            for down in (True, False):
                host.call("input", event=dict(action="key", key="Escape", down=down))
                host.frames(2)
        mouse(end, False)
        host.frames(4)
        committed = widgets()[prefix + "box." + role]
        sample["released"] = committed
        assert all(abs(a-b) < .02 for a, b in zip(old if cancel else draft, committed)), sample
        if cancel:
            assert table.read_bytes() == original and stage()["poses"] == pose
            return
        assert table.read_bytes() != original
        sample["style"] = boxes()[role]
        if label:
            shot(label + "-saved")

    def adjust_style(name, delta, cancel=False):
        target = "story.layout." + name
        width = widgets()[target][2]
        start = 48 - width/2

        def move(at, down):
            host.call("input", event=dict(action="mouse", target=target, offset=[at, 0], down=down))
            host.frames(3)

        original = table.read_bytes()
        move(start, False)
        move(start, True)
        move(start + delta, True)
        shot("layout-" + name + ("-cancel" if cancel else "-held"))
        assert table.read_bytes() == original and stage()["uiPreview"]
        if cancel:
            for down in (True, False):
                host.call("input", event=dict(action="key", key="Escape", down=down))
                host.frames(2)
        move(start + delta, False)
        host.frames()
        current = table.read_bytes()
        assert (current == original) == cancel
        if not cancel:
            value = json.loads(current)["value"]["skin"]["layout"][name]
            assert abs(value - (1 + delta/100)) < .05, (name, value, delta)
            history("Undo", original)
            history("Redo", current)
            receipt[name] = value

    open_panel(host, "story-writing", "story.mode.layout")
    original_slot = host.workspace()["panels"]["story-writing"]["rect"]
    click("story.mode.layout")
    host.frames(12)
    ws = host.workspace()
    assert ws["panels"]["story-writing"]["selected"] and ws["panels"]["viewport"]["selected"]
    assert ws["panels"]["story-writing"]["rect"] != ws["panels"]["viewport"]["rect"]
    now = stage()
    assert now.get("uiPreview") and now["source"] == "preview" and now["active"], now
    assert now["post"]["lutDimension"] == 2 and now["post"]["lut"] == "assets:/sunset.azlut", now
    receipt["stagePost"] = now["post"]
    scene = widgets()
    receipt["initial"] = {i: scene["story.layout.box." + i] for i in ROLES}
    receipt["viewport"] = scene["viewport.image"]
    print("layout", receipt["initial"], receipt["viewport"], flush=True)
    shot("layout-tools")
    click("story.layout.snap")
    assert all("story.layout.handle." + str(i) in widgets() for i in range(8))
    drag("actors", -120, 0, label="layout-pose")
    moved = table.read_bytes()
    history("Undo", before)
    assert stage()["poses"] == now["poses"]
    shot("layout-undo")
    history("Redo", moved)
    shot("layout-redo")
    drag("actors", 78, 44, 0)
    drag("dialog", 44, -26, 0, label="layout-panel")
    drag("dialog", -44, -12, 3)
    drag("choices", -42, -18, cancel=True)
    drag("choices", -42, -18, label="layout-options")
    drag("save", -48, -22)
    drag("load", -48, -22)
    final = table.read_bytes()
    receipt["boxes"] = boxes()
    assert set(ROLES) == set(boxes())
    click("story.layout.reset")
    assert "load" not in boxes()
    history("Undo", final)
    shot("layout-guides")
    click("story.layout.guides")
    assert "story.layout.box.dialog" not in widgets() and stage()["uiPreview"]
    shot("layout-skin")
    adjust_style("fontScale", 22, cancel=True)
    adjust_style("fontScale", 32)
    shot("layout-font")
    adjust_style("panelOpacity", -39)
    shot("layout-styled")
    assert pixels("layout-skin") != pixels("layout-font") != pixels("layout-styled")
    assert pixels("layout-fontScale-held") == pixels("layout-font")
    assert pixels("layout-panelOpacity-held") == pixels("layout-styled")
    assert boxes() == receipt["boxes"]
    final = table.read_bytes()
    click("story.layout.guides")
    click("story.layout.choices")
    assert "story.layout.box.choices" not in widgets()
    click("story.layout.choices")
    assert "story.layout.box.choices" in widgets()
    bad = json.loads(final)["value"]["skin"]["layout"]
    bad["targets"] = {"dialog": "missing-plate"}
    host.edit("skin-patch", field="layout", value=bad)
    host.frames()
    assert "story.layout.retry" in widgets() and not stage().get("uiPreview")
    shot("layout-missing")
    history("Undo", final)
    click("story.mode.writing")
    host.frames(10)
    assert host.workspace()["panels"]["story-writing"]["rect"] == original_slot
    assert not stage().get("uiPreview") and stage()["source"] == "preview"
    click("story.play-options")
    click("story.play-current")
    assert stage()["source"] == "runtime" and not stage().get("uiPreview")
    shot("layout-playing")
    click("stop")
    open_panel(host, "story-writing", "story.mode.layout")
    click("story.mode.layout")
    assert stage()["uiPreview"] and set(boxes()) == set(ROLES)
    assert table.read_bytes() == final and expected == [digest(p) for p in others]
    assert json.loads(final)["value"]["revision"] == json.loads(before)["value"]["revision"]
    shutil.copyfile(table, host.output / "layout.azluadata")
    receipt["style"] = digest(table)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--pipeline-cache", type=Path)
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    source, editor = args.source.resolve(strict=True), args.editor.resolve(strict=True)
    if args.output:
        replay(source, editor, args.output.resolve(), args.pipeline_cache)
    else:
        with tempfile.TemporaryDirectory(prefix="story-layout-") as temporary:
            replay(source, editor, Path(temporary) / "replay", args.pipeline_cache)


def replay(source, editor, output, pipeline_cache):
    assert not output.exists() and not output.is_relative_to(source)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    project = output / "界面布局"
    shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure", "__pycache__", "Translations"))
    seed_pipeline_cache(project, pipeline_cache)
    receipt = dict(passed=False, physicalInput=False, executable=digest(editor), clicks=[], drags=[], images={})
    try:
        with GraphHost(editor, project / "project.azureproject", output, startup_timeout=66) as host:
            try:
                exercise(host, project, receipt)
            except Exception:
                if host.process.poll() is None:
                    screenshot(host, "layout-failure")
                raise
        receipt["passed"] = True
    finally:
        (output / "layout.json").write_bytes((json.dumps(receipt, ensure_ascii=False, indent=2) + "\n").encode())
    print("PASS", receipt["style"], len(receipt["drags"]), len(receipt["clicks"]))


if __name__ == "__main__":
    main()
