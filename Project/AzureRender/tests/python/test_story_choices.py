"""Exercise typed branch editing, position changes and cancellation in the editor."""
import engine_paths
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil
import sys

from graph_input import GraphHost, open_panel, story_wire
from test_editor_publish_receipt import digest, fill, screenshot, seed_pipeline_cache


def exercise(host, home, proof):
    sheet = home / "assets/chapters/night.azluadata"
    original = sheet.read_bytes()
    fixed = {file: digest(file) for file in (home / "assets").rglob("*")
             if file != sheet and file.suffix in {".azlualibs", ".azluadata", ".rml", ".azure2d"}}

    def options():
        data = json.loads(sheet.read_bytes())["value"]
        return next(row["choices"] for row in data["nodes"] if row["id"] == "answer")

    def click(key):
        target = key if key.startswith(("menu.", "tab.")) else "story.choice." + key
        widgets = host.workspace()["widgets"]
        assert target in widgets, (target, [k for k in widgets if k.startswith("story.choice.")][:32])
        host.click(target)
        proof["actions"].append(target)
        assert not host.workspace()["uiErrors"], host.workspace()["uiErrors"]

    def enter(key, text):
        fill(host, "story.choice." + key, text)
        proof["actions"].append([key, text])

    def shot(name):
        image = screenshot(host, name, keep_pointer=True)
        proof["pictures"][name] = digest(image)

    def change_history(action, expected):
        click("menu.Edit")
        click("menu." + action)
        assert sheet.read_bytes() == expected, action

    def branch(index):
        host.click("story.overflow")
        click("open")
        click("row." + str(index))

    def apply():
        click("apply")
        assert "story.choice.apply" not in host.workspace()["widgets"]

    assert "story.choice.edit" in {row["id"] for row in host.call("describe")["edits"]}
    initial = options()
    assert initial[5]["id"] == "relay"
    open_panel(host, "story-writing", "story.overflow")
    fill(host, "story.graph.search", "answer")
    assert host.edit("workbench.sequence")["node"] == "answer"

    if len(initial) == 512:
        host.click("story.graph.fit")
        assert "story.graph" in host.workspace()["widgets"]
        host.click("story.overflow")
        host.click("story.graph.focus")
        host.click("story.overflow")
        click("open")
        enter("search", "unmatched-source")
        shot("choices-empty")
        assert "story.choice.text" not in host.workspace()["widgets"], "A hidden row is still editable"
        enter("search", "channel-511")
        assert [k for k in host.workspace()["widgets"] if k.startswith("story.choice.row.")] == ["story.choice.row.511"]
        click("duplicate")
        click("add")
        assert "story.choice.key" not in host.workspace()["widgets"]
        enter("text", "守听 {signals} 组呼号")
        click("when.station")
        click("when.station.op")
        click("when.station.op.ne")
        enter("when.station.value", "南岸")
        click("set.station")
        enter("set.station.value", "北岸")
        shot("choices-511")
        assert sheet.read_bytes() == original
        apply()
        expected = dict(initial[510], text="守听 {signals} 组呼号",
                        when={"station": dict(op="!=", value="南岸")},
                        set={"reply": 511, "station": "北岸"})
        assert options() == [*initial[:510], expected, initial[-1]], options()[510]
        changed = sheet.read_bytes()
        change_history("Undo", original)
        change_history("Redo", changed)
        assert all(digest(path) == value for path, value in fixed.items())
        proof.update(sheet=digest(sheet), protected=len(fixed), originalChoice=511,
                     count=len(initial), replacement=expected)
        return

    assert len(initial) == 6
    host.click("story.overflow")
    host.click("story.workspace.expand")
    # One local draft, including an invalid caption, must not leak to disk.
    branch(6)
    shot("choices-start")
    enter("text", "[b]unfinished")
    click("apply")
    assert "story.choice.apply" in host.workspace()["widgets"] and sheet.read_bytes() == original
    shot("choices-rejected")
    click("reset")
    enter("text", "Cancel this draft")
    click("cancel")
    assert sheet.read_bytes() == original
    host.click("story.overflow")
    click("open")
    enter("search", "relay")
    assert [k for k in host.workspace()["widgets"] if k.startswith("story.choice.row.")] == ["story.choice.row.6"]
    click("row.6")
    enter("text", "向岸台转发 {signals} 组呼号")
    assert "story.choice.target" not in host.workspace()["widgets"]
    shot("choices-target")
    click("when.signals")
    click("when.signals.op")
    click("when.signals.op.ge")
    enter("when.signals.value", "1")
    click("set.reply.op")
    click("set.reply.op.add")
    enter("set.reply.value", "19")
    click("set.light")
    click("set.light.value")
    shot("choices-edit")
    assert sheet.read_bytes() == original
    apply()
    edited = sheet.read_bytes()
    assert options()[5]["next"] == initial[5]["next"]
    story_wire(host, "answer", 105, "wind")
    changed = sheet.read_bytes()
    expected = dict(id="relay", text="向岸台转发 {signals} 组呼号", next="wind",
                    when={"signals": dict(op=">=", value=1)},
                    set={"reply": dict(op="+=", value=19), "light": True})
    assert options() == initial[:5]+[expected], options()[-1]
    change_history("Undo", edited)
    change_history("Undo", original)
    change_history("Redo", edited)
    change_history("Redo", changed)
    proof["replacement"] = expected

    branch(6)
    enter("position", "2")
    shot("choices-move")
    apply()
    assert options() == [initial[0], expected, *initial[1:5]]
    change_history("Undo", changed)
    branch(6)
    click("duplicate")
    assert "story.choice.key" not in host.workspace()["widgets"]
    enter("text", "备用信道")
    apply()
    assert host.edit("story.describe")["pendingRoutes"] and sheet.read_bytes() == changed
    story_wire(host, "answer", 106, "wind")
    generated = options()[6]["id"]
    assert generated and generated != "relay" and options()[6] == dict(expected, id=generated, text="备用信道")
    seven = sheet.read_bytes()
    branch(7)
    click("remove")
    shot("choices-remove")
    assert sheet.read_bytes() == seven
    apply()
    assert options() == [*initial[:5], expected]
    change_history("Undo", seven)
    change_history("Undo", changed)
    change_history("Undo", changed)

    host.click("story.overflow")
    click("open")
    click("add")
    enter("text", "追加选项")
    apply()
    story_wire(host, "answer", 106, "home")
    assert len(options()) == 7 and options()[6]["id"] and options()[6]["next"] == "home"
    change_history("Undo", changed)
    change_history("Undo", changed)

    # The visible fifth row now refers to original choice six. Keep this final
    # chapter for downstream playable package or authoring validation.
    branch(1)
    click("when.signals")
    click("when.signals.op")
    click("when.signals.op.ge")
    enter("when.signals.value", "2")
    apply()
    assert options()[0] == dict(initial[0], when={"signals": dict(op=">=", value=2)})
    assert options()[1:] == initial[1:5]+[expected]
    assert all(digest(path) == value for path, value in fixed.items())
    assert host.edit("story.check")["errors"] == 0
    proof.update(sheet=digest(sheet), protected=len(fixed), visibleChoice=5, targets=["wind", "home"])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    parser.add_argument("--many", action="store_true", help="Filter and edit a document at the row limit")
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    source, editor = args.source.resolve(strict=True), args.editor.resolve(strict=True)
    output = args.output.resolve()
    assert not output.exists() and not output.is_relative_to(source)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    home = output / "分支编辑"
    shutil.copytree(source, home, ignore=shutil.ignore_patterns(".azure", "__pycache__", "Translations", "*.azmeta"))
    if args.many:
        sys.path.insert(0, str(engine_paths.ROOT/"examples/after-rain/tests"))
        from check_player import expand_choices
        expand_choices(home / "assets")
        path = home / "assets/story.azluadata"
        story = json.loads(path.read_bytes())
        story["value"]["variables"]["station"] = "东岸"
        path.write_text(json.dumps(story, ensure_ascii=False, indent=2), encoding="utf-8")
    seed_pipeline_cache(home, args.pipeline_cache)
    proof = dict(editor=digest(editor), actions=[], pictures={}, passed=False, physicalInput=False)
    try:
        with GraphHost(editor, home/"project.azureproject", output, startup_timeout=60) as host:
            try:
                exercise(host, home, proof)
            except Exception:
                if host.process.poll() is None:
                    screenshot(host, "choices-failure", keep_pointer=True)
                raise
        proof["passed"] = True
    finally:
        (output / "choices.json").write_text(json.dumps(proof, ensure_ascii=False, indent=2), encoding="utf-8")
    print("PASS", len(proof["actions"]), len(proof["pictures"]), proof["sheet"])


if __name__ == "__main__":
    main()
