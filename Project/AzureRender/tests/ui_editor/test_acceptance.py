"""Window acceptance with separate editor and Player processes."""
import argparse
import json
from pathlib import Path

from test_window import (StudioHost, canvas_option, capture, click, drag, enter, fixture, layout, measure,
                         reopen_saved, save_from_canvas, widgets)
from player_pixels import run_player


def find(frame, name):
    return next(row for row in frame["nodes"] if row["id"] == name)


def mock(host, project):
    def choose(field, value):
        control = "ui.mock." + field
        assert control in widgets(host) and control + "." + value not in widgets(host)
        click(host, control)
        click(host, control + "." + value)

    def capture_preview(label):
        # Mock data lives in Palette. The rendered document is on its sibling Scene tab.
        click(host, "tab.viewport")
        assert {"ui.canvas", "viewport.image"} <= widgets(host).keys()
        shot = capture(host, label)
        click(host, "tab.ui-palette")
        assert "ui.mock.load" in widgets(host)
        return shot

    rml = project.parent / "assets/hud.rml"
    raw = rml.read_bytes()
    before = host.edit("ui.describe")
    click(host, "tab.ui-hierarchy")
    click(host, "tab.ui-inspector")
    click(host, "tab.ui-palette")
    host.edit("ui.select", id="inspect")
    host.frames()
    click(host, "ui.mock.load")
    frame = measure(host)
    assert frame["mock"]["languages"] == ["en", "zh"], frame["mock"]
    assert not find(frame, "message")["clipped"] and find(frame, "message")["text"] == "Continue?"
    colors = {}
    for mode, value in (("hover", "#8b63fc"), ("active", "#ec9656"),
                        ("disabled", "#6e738e"), ("normal", "#3851c5")):
        choose("state", mode)
        frame = measure(host)
        assert frame["mock"]["state"] == mode, frame["mock"]
        colors[mode] = find(frame, "inspect")["computed"]["background-color"]
        assert colors[mode] == value, colors
    choose("language", "zh")
    short = measure(host)
    assert short["mock"]["language"] == "zh" and not find(short, "message")["clipped"]
    assert find(short, "message")["text"] == "是否继续？"
    assert find(short, "accept")["text"] == "确定"
    zh = capture_preview("zh")
    choose("length", "long")
    choose("state", "disabled")
    frame = measure(host)
    label = find(frame, "message")
    assert label["overflowX"] and label["clipped"], label
    click(host, "ui.issue." + str(label["key"]))
    assert host.edit("ui.describe")["id"] == "message"
    shot = capture_preview("clipped")
    choose("language", "en")
    assert find(measure(host), "message")["clipped"]
    choose("length", "normal")
    assert not find(measure(host), "message")["clipped"]
    previous = measure(host)["mock"]
    host.edit("ui.mock", passed=False, file="assets:/../missing.json")
    host.edit("ui.mock", passed=False, language="unknown")
    host.edit("ui.mock", passed=False, state="invalid")
    assert measure(host)["mock"] == previous
    click(host, "ui.mock.unload")
    restored = measure(host)
    assert not restored["mock"]["enabled"]
    assert find(restored, "inspect")["computed"]["background-color"] == "#3851c5"
    after = host.edit("ui.describe")
    assert raw == rml.read_bytes() and before["nodes"] == after["nodes"] and not after["dirty"]
    assert before["generation"] == after["generation"]
    return dict(colors=colors, short=zh, clipped=shot, overflowX=label["overflowX"],
                target=label["id"], clean=True)


def hud(host, project):
    result = layout(host, project)
    for name, delta in (("inspect", [50, 96]), ("popup", [-64, -52])):
        host.edit("ui.select", id=name)
        host.frames()
        motion = drag(host, "ui.selection", delta)
        host.edit("history.undo")
        assert measure(host)["bounds"] == motion["start"]
        host.edit("history.redo")
        assert measure(host)["bounds"] == motion["end"]
        result[name] = motion
    host.edit("ui.rule", href="hud.rcss", selector="#accept", styles={"background-color": "#694298"})
    host.frames()
    save_from_canvas(host)
    reopen_saved(host, "assets:/hud.rml")
    host.edit("ui.select", id="popup")
    host.frames()
    assert not host.edit("ui.describe")["dirty"]
    result["final"] = measure(host)
    assert "data-action='inspect'" in (project.parent / "assets/hud.rml").read_text(encoding="utf-8")
    for name in ("inspect", "popup"):
        assert find(result["final"], name)["bounds"] == result[name]["end"]
    assert find(result["final"], "health")["bounds"] == result["resized"]["end"]
    result["capture"] = capture(host, "hud-saved")
    return result


def novel(host, project):
    assert set(host.workspace()["plugins"]) == {"narrative", "ui-editor"}
    binding = host.edit("ui.open", node="director")
    assert binding["node"] == "director" and binding["document"] == "assets:/dialog.rml" and binding["asset"], binding
    click(host, "tab.ui-hierarchy")
    click(host, "tab.ui-palette")
    click(host, "tab.ui-inspector")
    click(host, "tab.viewport")
    rml = project.parent / "assets/dialog.rml"
    css = rml.with_suffix(".rcss")
    original = css.read_bytes()
    host.edit("ui.select", id="dialog")
    host.edit("ui.rule", href="dialog.rcss", selector="#dialog",
              styles={"background-color": "#39214f", "height": "184px"})
    host.frames()
    assert measure(host)["bounds"] == [96, 496, 1088, 184]
    host.edit("ui.select", id="vn-save")
    host.frames()
    enter(host, "ui.attr.class", "save-slot")
    host.edit("ui.patch", styles={"background-color": "#ba5039", "font-size": "20px"})
    host.edit("ui.select", id="slots")
    host.frames()
    canvas_option(host, "ui.snap")
    slots = drag(host, "ui.selection", [-60, 24])
    assert css.read_bytes() == original
    before = measure(host)
    save_from_canvas(host)
    assert not host.edit("ui.describe")["dirty"]
    assert css.read_bytes() == original.replace(b"#131736", b"#39214f").replace(b"160px", b"184px")
    source = rml.read_bytes()
    assert b"data-action='vn-save'" in source and b"class=\"save-slot\"" in source and b"data-action='vn-load'" in source
    reopen_saved(host, "assets:/dialog.rml")
    host.edit("ui.select", id="vn-save")
    host.frames()
    final = measure(host)
    assert before["nodes"] == final["nodes"]
    assert find(final, "vn-save")["computed"]["background-color"] == "#ba5039"
    return dict(final=final, slots=slots, capture=capture(host, "dialogue"))


def plugin_state(host, active):
    state = host.workspace()
    commands = sorted(c["id"] for c in host.call("describe")["edits"])
    owned = [c for c in commands if c.startswith("ui.")]
    panels = sorted(state["panels"])
    assert not state["uiErrors"], state["uiErrors"]
    assert host.edit("plugin.describe")["active"] == state["plugins"] == (["ui-editor"] if active else [])
    for name in ("ui-hierarchy", "ui-palette", "ui-inspector"):
        assert (name in panels) == active
    assert ("uiEditor" in state) == ("uiCanvas" in state) == active
    if active:
        assert {"ui.open", "ui.create", "ui.attach", "ui.create-and-attach", "ui.duplicate",
                "ui.patch", "ui.mock", "ui.anchor", "ui.measure"} <= set(owned)
        assert state["uiEditor"]["loaded"] and not state["uiEditor"]["dirty"]
        assert not state["uiCanvas"]["mock"]["enabled"]
        click(host, "tab.ui-hierarchy")
        assert "ui.save" in widgets(host)
        click(host, "tab.viewport")
        assert {"ui.canvas", "viewport.image"} <= widgets(host).keys()
        assert measure(host)["nodes"]
    else:
        assert not owned and not any(k.startswith(("ui.", "tab.ui-", "panel.ui-")) for k in state["widgets"])
    return dict(commands=commands, panels=panels, owned=owned)


def switch(host, project, bare):
    baseline = plugin_state(host, False)
    if bare:
        original = host.workspace()
        assert "ui-editor" not in {row["id"] for row in host.edit("package.list")["packages"]}
        host.edit("project.open", path=str(project))
        host.frames(10)
        now = host.workspace()
        assert now["project"] == original["project"] and now["document"] == original["document"]
        failure, = [item for item in now["feedback"] if item["source"] == "project.open"
                    and item not in original["feedback"]]
        assert failure["severity"] == "error" and failure["message"], failure
        assert plugin_state(host, False) == baseline
        return dict(bare=True, commands=len(baseline["commands"]), unavailable=failure["message"],
                    capture=capture(host, "bare"))
    for i in range(2):
        host.edit("project.open", path=str(project))
        host.frames(10)
        enabled = plugin_state(host, True)
        assert set(enabled["commands"]) == set(baseline["commands"]) | set(enabled["owned"])
        if i == 0:
            before = enabled
        else:
            assert enabled == before
        host.edit("ui.mock", file="assets:/bindings.json", language="zh", state="hover")
        host.edit("ui.select", id="popup")
        host.frames()
        assert "ui.selection" in widgets(host)
        host.edit("project.open", path=str(project.parent.parent / "off/project.azureproject"))
        host.frames(10)
        assert baseline == plugin_state(host, False)
    return dict(cycles=2, removed=enabled["owned"], remaining=len(baseline["commands"]),
                panelsRemoved=sorted(set(enabled["panels"]) - set(baseline["panels"])),
                capture=capture(host, "unloaded"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--case", choices=["novel", "hud", "mock", "switch", "bare"], required=True)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--player", type=Path)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    if args.case in ("novel", "hud") and not args.player:
        parser.error("The dual-process cases require --player")
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    project = fixture(output, "novel" if args.case == "novel" else "hud")
    startup = fixture(output, enabled=False) if args.case in ("switch", "bare") else project
    with StudioHost(args.executable.resolve(), startup, output / "editor", startup_timeout=80) as host:
        if args.case in ("switch", "bare"):
            receipt = switch(host, project, args.case == "bare")
        else:
            receipt = {"novel": novel, "hud": hud, "mock": mock}[args.case](host, project)
        assert not host.workspace()["uiErrors"]
    result = output / "result.json"
    result.write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    if args.case in ("novel", "hud"):
        receipt["player"] = run_player(args.player.resolve(), project, output, receipt["final"], novel=args.case == "novel")
        result.write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print(args.case, receipt.get("player", receipt))


if __name__ == "__main__":
    main()
