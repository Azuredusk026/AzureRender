"""Verify authoring tools in one editor, using only the template rectangles."""
from engine_paths import ROOT
import argparse
import json
from pathlib import Path
import uuid
import wave

from graph_input import GraphHost, open_panel, story_wire
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest, screenshot


def make_pair(project):
    manifest = json.loads(project.read_bytes())
    manifest["startupScene"] = "assets:/legacy.azurelevel"
    project.write_text(json.dumps(manifest, indent=2), encoding="utf-8")
    # Two silent sources and a disabled one. Nothing is recorded or played.
    with wave.open(str(project.parent / "assets/blank.wav"), "wb") as audio:
        audio.setparams((1, 2, 16000, 0, "NONE", ""))
        audio.writeframes(bytes(3200))
    scene_file = project.parent / "assets/legacy.azurelevel"
    scene = json.loads(scene_file.read_bytes())
    for name, enabled in (("muted", False), ("relay", True), ("second", True)):
        source = dict(type="azure.audio-source", version=1, data=dict(asset="assets:/blank.wav", enabled=enabled))
        scene["nodes"].append(dict(id=name, components={"azure.audio-source": source}))
    scene_file.write_text(json.dumps(scene, indent=2), encoding="utf-8")
    table = project.parent / "assets/legacy.azluadata"
    record = json.loads(table.read_bytes())
    book = record["value"]
    book["skin"]["colors"] = {"ink": "#eeeeee"}
    ids = ("cube", "goal")
    book["cast"] = {name: dict(name=name, layers=[name], color="ink",
                              expressions={"normal": {name: 0}}) for name in ids}
    book["nodes"][0]["actors"] = [
        dict(actor=name, expression="normal", offset=[0, 0], scale=1) for name in ids]
    table.write_text(json.dumps(record, indent=2), encoding="utf-8")
    return table


def center(rect):
    x, y, w, h = rect
    return x + w / 2, y + h / 2


def exercise(host, table, report):
    original = table.read_bytes()
    prefix = "overlays-" + uuid.uuid4().hex[:8]

    def book():
        return json.loads(table.read_bytes())["value"]

    def widgets():
        current = host.workspace()
        assert not current["uiErrors"], current["uiErrors"]
        return current["widgets"]

    def click(name):
        assert name in widgets(), (name, sorted(k for k in widgets() if k.startswith("story.")))
        host.click(name)
        report["clicks"].append(name)

    def shot(label):
        path = screenshot(host, prefix + "-" + label, keep_pointer=True)
        report["captures"][label] = dict(image=path.name, sha256=digest(path))

    def history(name, expected):
        click("menu.Edit")
        click("menu." + name)
        assert table.read_bytes() == expected, (name, digest(table))

    def drag(start, delta, *, cancel=False, preview=False):
        before = table.read_bytes()
        cx, cy = center(widgets()["viewport.image"])
        x, y = start[0] - cx, start[1] - cy
        dx, dy = delta

        def mouse(progress, pressed):
            host.call("input", event=dict(action="mouse", target="viewport.image",
                                         offset=[x + progress * dx, y + progress * dy], down=pressed))
            host.frames(3)

        mouse(0, False)
        mouse(0, True)
        mouse(.5, True)
        mouse(1, True)
        if preview:
            assert table.read_bytes() == before, "Held gesture wrote a file"
        if cancel:
            for down in (True, False):
                host.call("input", event=dict(action="key", key="Escape", down=down))
                host.frames(2)
        mouse(1, False)
        host.frames(4)
        if cancel:
            assert table.read_bytes() == before, "Cancel committed the draft"
        report["drags"].append(dict(start=start, delta=delta, cancel=cancel, graph=digest(table)))

    open_panel(host, "story-writing", "story.workspace.expand")
    if "viewport.image" not in widgets():
        # Dock writing below the scene so both the overlay and the graph
        # remain live in workspaces that open them on the same tab strip.
        for target, down, y in (("tab.story-writing", False, 0), ("tab.story-writing", True, 0),
                                ("panelrect.viewport", True, 58), ("panelrect.viewport", True, 58),
                                ("panelrect.viewport", False, 58)):
            host.call("input", event=dict(action="mouse", target=target, down=down, offset=[0, y]))
            host.frames(5)
        assert "viewport.image" in widgets() and "story.graph" in widgets()
    check = host.edit("story.check")
    assert check["errors"] == 0, check
    for dialog in ("check", "choice", "variable", "cast"):
        click("story.check" if dialog == "check" else "story." + dialog + ".open")
        close = "story.check.close" if dialog == "check" else "story." + dialog + ".cancel"
        assert close in widgets(), dialog
        if dialog == "check":
            shot("diagnostic")
        click(close)
        assert close not in widgets() and table.read_bytes() == original, dialog

    viewport = widgets()["viewport.image"]
    cx, cy = center(viewport)
    density = max(viewport[2] / 640, viewport[3] / 360)
    # Empty space must never move the first actor. Both targets come from
    # the very same project layers used to render the viewport.
    drag((cx, cy), (14, 10))
    assert table.read_bytes() == original, "Empty canvas captured a pose"
    content = json.loads((table.parent / "board.azure2d").read_bytes())
    right = next(item for item in content["items"] if item["id"] == "goal")
    x, y = center(right["rect"])
    shot("actors")
    grab = (cx + (x - 320) * density, cy + (y - 180) * density)
    drag(grab, (-32, 18), cancel=True, preview=True)
    drag(grab, (54, 28), preview=True)
    placed = table.read_bytes()
    actors = book()["nodes"][0]["actors"]
    assert actors[0]["offset"] == [0, 0] and actors[1]["actor"] == "goal", actors
    for actual, delta in zip(actors[1]["offset"], (54, 28)):
        assert abs(actual * density - delta) < 1.5, (actors, density)
    report["poses"] = actors
    shot("moved")
    history("Undo", original)
    history("Redo", placed)
    history("Undo", original)

    click("story.mode.explore")
    click("story.hotspot.add")
    drag((cx - 145, cy - 75), (126, 82), preview=True)
    draft = host.edit("story.describe")
    assert draft["pendingRoutes"] and table.read_bytes() == original
    assert "node" not in draft["document"]["hotspots"][0]
    click("story.mode.writing")
    story_wire(host, "start", 1000, "end")
    click("story.mode.explore")
    created = table.read_bytes()
    region, = book()["hotspots"]
    name = "story.hotspot.box." + region["id"]
    assert region["node"] == "end" and region["source"] == "start", region
    first = widgets()[name]
    shot("area")
    drag(center(first), (30, 14), cancel=True, preview=True)
    drag(center(first), (42, 18), preview=True)
    relocated = table.read_bytes()
    second = widgets()[name]
    assert all(abs(b - a - offset) < 1.5 for a, b, offset in zip(first, second, (42, 18, 0, 0)))
    corner = center(widgets()["story.hotspot.corner.3"])
    drag(corner, (36, 18), preview=True)
    resized = table.read_bytes()
    third = widgets()[name]
    assert all(abs(b - a - offset) < 1.5 for a, b, offset in zip(second, third, (0, 0, 36, 18)))
    shot("resized")
    report["boxes"] = [first, second, third]
    history("Undo", relocated)
    history("Undo", created)
    history("Undo", original)
    assert host.edit("story.describe")["pendingRoutes"]
    history("Undo", original)
    assert not host.edit("story.describe")["pendingRoutes"]
    history("Redo", original)
    history("Redo", created)
    history("Redo", relocated)
    history("Redo", resized)
    history("Undo", relocated)
    history("Undo", created)
    history("Undo", original)
    history("Undo", original)

    click("story.mode.layout")
    host.frames()
    state = json.loads(host.query("render.layered2d"))
    assert state.get("uiPreview"), state
    click("story.layout.snap")
    click("story.layout.select.dialog")
    initial = widgets()["story.layout.box.dialog"]
    drag(center(initial), (28, -27), preview=True)
    shifted = table.read_bytes()
    final = widgets()["story.layout.box.dialog"]
    assert shifted != original and all(abs(b - a - offset) < 1.5
                                       for a, b, offset in zip(initial, final, (28, -27, 0, 0)))
    report["dialog"] = [initial, final]
    shot("dialog")
    history("Undo", original)
    history("Redo", shifted)
    history("Undo", original)
    click("story.mode.writing")
    assert not json.loads(host.query("render.layered2d")).get("uiPreview")
    assert not any(k.startswith(("story.hotspot.", "story.layout.")) for k in widgets())
    click("story.workspace.expand")
    host.call("input", event=dict(action="mouse", target="story.ending", down=False))
    host.frames(4)
    host.call("input", event=dict(action="wheel", y=-6))
    host.frames(8)
    click("story.audio.entity")
    assert sorted(k for k in widgets() if k.startswith("story.audio.option.")) == [
        "story.audio.option.0", "story.audio.option.1"]
    shot("audio")
    click("story.audio.option.0")

    def entities():
        return [row["entity"] for row in book()["nodes"][0]["audio"]]

    assert entities() == ["relay"]
    first = table.read_bytes()
    click("story.audio.entity")
    click("story.audio.option.1")
    assert entities() == ["second", "relay"]
    pair = table.read_bytes()
    click("story.audio.remove")
    assert entities() == ["relay"], "Removal did not follow the selected source"
    history("Undo", pair)
    click("story.audio.entity")
    click("story.audio.option.1")
    assert table.read_bytes() == pair, "Selecting an existing cue changed it"
    click("story.audio.remove")
    assert entities() == ["relay"]
    history("Undo", pair)
    history("Undo", first)
    history("Undo", original)
    assert table.read_bytes() == original and host.edit("story.check") == check
    report["restored"] = digest(table)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    args = parser.parse_args()
    program = args.executable.resolve()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    project = copy_project(ROOT / "examples/narrative", out / "画布", ["narrative"], args.pipeline_cache)
    table = make_pair(project)
    report = dict(binary=digest(program), original=digest(table), clicks=[], drags=[], captures={})
    with GraphHost(program, project, out / "edit", startup_timeout=65) as host:
        exercise(host, table, report)
    assert digest(program) == report["binary"] and digest(table) == report["original"]
    (out / "overlays.json").write_text(json.dumps(report, indent=2), encoding="utf-8")
    print("Verified isolated dialogs, two poses, region editing, layout and history", out)


if __name__ == "__main__":
    main()
