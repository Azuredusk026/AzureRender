"""Replay the variable catalog, entry assignments and reference navigation on a copy."""
import engine_paths
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil
import sys

from graph_input import GraphHost, open_panel
from test_editor_publish_receipt import digest, fill, screenshot, seed_pipeline_cache


def read(path):
    return json.loads(path.read_bytes())


def write(path, data):
    path.write_bytes((json.dumps(data, ensure_ascii=False, indent=2) + "\n").encode("utf8"))


def exercise(host, home, proof, many):
    assets = home/"assets"
    main, night, en = (assets/"story.azluadata", assets/"chapters/night.azluadata", assets/"en.azluadata")
    files = [p for p in assets.rglob("*") if p.suffix in {".azlualibs", ".azluadata", ".rml", ".azure2d"}]
    original = {f: f.read_bytes() for f in files}

    def same_except(*allowed):
        assert all(f.read_bytes() == original[f] for f in files if f not in allowed)

    def click(key):
        target = key if key.startswith(("menu.", "tab.", "story.")) else "story.variable." + key
        assert target in host.workspace()["widgets"], target
        host.click(target)
        proof["actions"].append(target)
        assert not host.workspace()["uiErrors"], host.workspace()["uiErrors"]

    def enter(key, value):
        target = key if key.startswith("story.") else "story.variable." + key
        fill(host, target, value)
        proof["actions"].append([target, value])

    def shot(key):
        proof["pictures"][key] = digest(screenshot(host, key))

    def history(key, path, expected):
        click("menu.Edit")
        click("menu." + key)
        assert path.read_bytes() == expected

    def apply():
        click("apply")
        assert "story.variable.apply" not in host.workspace()["widgets"]

    def variable(name):
        host.click("story.overflow")
        click("open")
        click("row." + name)

    def stage():
        return host.edit("workbench.sequence")["node"]

    def scan(**args):
        return host.edit("story.variable.references", **args)

    open_panel(host, "story-writing", "story.overflow")
    click("story.overflow")
    click("story.workspace.expand")
    if many:
        # Only a translation contains this name, repeated in one field.
        data = scan()
        private = data["variables"]["coast"]
        assert data["complete"] and private["total"] == private["reads"] == 1
        assert private["sites"][0] == dict(file="assets:/en.azluadata", node="answer", field="line/answer",
                                          read=True, write=False)
        host.edit("variable-remove", passed=False, id="coast", expected="湾")
        variable("coast")
        shot("variable-translation")
        click("remove")
        click("site.1")
        assert stage() == "answer"
        totals = data["variables"]["signals"]
        assert totals["total"] > 1000
        variable("signals")
        click("next")
        shot("variable-page")
        click("prev")
        click("site.1")
        assert stage() == "code"
        last = ((totals["total"]-1)//data["pageSize"])*data["pageSize"]
        end = scan(id="signals", offset=last)["variables"]["signals"]
        assert end["total"] == totals["total"] == last+len(end["sites"])
        assert end["sites"][-1]["file"] == "assets:/en.azluadata"

        # A translation can change after the list was drawn. Removal must
        # re-scan the actual source, including dependencies on disk.
        variable("spare")
        click("remove")
        locale = read(en)
        locale["value"]["strings"]["line/home"] += " {spare}"
        write(en, locale)
        click("apply")
        assert "story.variable.apply" in host.workspace()["widgets"]
        shot("variable-conflict")
        click("cancel")
        en.write_bytes(original[en])
        same_except()
        proof.update(translationOnly=private, total=totals["total"], lastOffset=last,
                     end=end, first=totals["sites"], protected=len(original))
        return

    index = scan()
    assert index["complete"]
    signals = index["variables"]["signals"]
    assert [s["node"] for s in signals["sites"]] == ["code", "answer", "answer"]
    assert signals["total"] == signals["reads"] == 3 and signals["writes"] == 1
    variable("signals")
    shot("variable-sites")
    click("site.3")
    assert stage() == "answer"
    # A legacy .wav reference needs a real replacement in both editors.
    variable("ambientPath")
    click("initial")
    shot("variable-resource")
    click("initial.option.0")
    same_except()
    apply()
    selected = read(main)["value"]["variables"]["ambientPath"]
    assert selected.startswith("assets:/") and selected.endswith(".wav")
    assert (assets / selected.removeprefix("assets:/")).is_file()
    history("Undo", main, original[main])
    host.click("story.overflow")
    click("open")
    click("entry")
    click("set.ambientPath")
    click("set.ambientPath.value")
    click("set.ambientPath.value.option.0")
    same_except()
    apply()
    node = next(row for row in read(night)["value"]["nodes"] if row["id"] == "answer")
    assert node["set"]["ambientPath"] == selected
    history("Undo", night, original[night])
    proof["asset"] = selected
    host.click("story.overflow")
    click("open")
    enter("search", "absent")
    assert "story.variable.initial" not in host.workspace()["widgets"]
    click("add")
    enter("name", "signals")
    click("apply")
    assert "story.variable.name" in host.workspace()["widgets"]
    shot("variable-duplicate")
    click("cancel")
    same_except()

    def variables():
        return read(main)["value"]["variables"]

    def create(name, kind, value):
        host.click("story.overflow")
        click("open")
        click("add")
        enter("name", name)
        click(kind)
        if kind == "boolean":
            click("initial")
        else:
            enter("initial", value)
        apply()
        assert variables()[name] == value, variables()

    create("tide", "number", 2.5)
    create("beacon", "boolean", True)
    create("station", "text", "北站")
    assert read(main)["value"]["revision"] == 4
    same_except(main)
    initial = main.read_bytes()
    variable("station")
    enter("initial", "灯塔")
    assert main.read_bytes() == initial
    apply()
    edited = main.read_bytes()
    assert variables()["station"] == "灯塔"
    history("Undo", main, initial)
    history("Redo", main, edited)

    variable("station")
    click("remove")
    shot("variable-removal")
    assert main.read_bytes() == edited
    apply()
    assert "station" not in variables()
    history("Undo", main, edited)
    assert stage() == "answer"

    def answer():
        return next(row for row in read(night)["value"]["nodes"] if row["id"] == "answer")

    host.click("story.overflow")
    click("open")
    click("entry")
    click("set.beacon")
    click("set.beacon.value")
    click("set.station")
    enter("set.station.value", "雾港")
    click("set.tide")
    click("set.tide.op")
    click("set.tide.op.add")
    enter("set.tide.value", "3.25")
    shot("variable-entry")
    same_except(main)
    apply()
    assert answer()["set"] == dict(tide=dict(op="+=", value=3.25), station="雾港", beacon=False)
    assigned = night.read_bytes()
    history("Undo", night, original[night])
    history("Redo", night, assigned)
    assert main.read_bytes() == edited
    variable("tide")
    click("remove")
    click("site.1")
    assert stage() == "answer"
    line = "收到 {signals} 组呼号。{station} 的潮位升至 {tide} 米。"
    host.call("input", event=dict(action="mouse", target="story.speaker", down=False))
    host.frames()
    host.call("input", event=dict(action="wheel", y=-1))
    host.frames()
    enter("story.dialogue", line)
    assert answer()["text"] == line, answer()
    variable("tide")
    shot("variable-tide")
    click("cancel")
    seen = scan()
    tide = seen["variables"]["tide"]
    assert seen["complete"] and tide["reads"] == tide["total"] == 2 and tide["writes"] == 1
    assert [s["field"] for s in tide["sites"]] == ["set.tide", "text"]
    assert host.edit("story.check")["errors"] == 0
    assert main.read_bytes() == edited and read(main)["value"]["revision"] == 5
    same_except(main, night)
    proof.update(index=signals, protected=len(files)-2, assignment=answer()["set"], variables=variables(),
                 line=line, tide=tide, revision=5, main=digest(main), sheet=digest(night))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    parser.add_argument("--many", action="store_true")
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    editor = args.editor.resolve(strict=True)
    source = args.source.resolve(strict=True)
    output = args.output.resolve()
    assert not output.exists() and not output.is_relative_to(source)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    home = output/"变量与引用"
    shutil.copytree(source, home, ignore=shutil.ignore_patterns(".azure", "__pycache__", "Translations", "*.azmeta"))
    if args.many:
        sys.path.insert(0, str(engine_paths.ROOT/"examples/after-rain/tests"))
        from check_player import expand_choices
        expand_choices(home/"assets")
        main = home/"assets/story.azluadata"
        doc = read(main)
        doc["value"]["variables"].update(coast="湾", spare=False)
        write(main, doc)
        en = home/"assets/en.azluadata"
        language = read(en)
        language["value"]["strings"]["line/answer"] += " {coast} / {coast}"
        write(en, language)
    else:
        main = home/"assets/story.azluadata"
        doc = read(main)
        doc["value"]["variables"]["ambientPath"] = "assets:/retired.wav"
        write(main, doc)
    seed_pipeline_cache(home, args.pipeline_cache)
    proof = dict(editor=digest(editor), actions=[], pictures={}, passed=False, physicalInput=False)
    try:
        with GraphHost(editor, home/"project.azureproject", output, startup_timeout=65) as host:
            try:
                exercise(host, home, proof, args.many)
            except Exception:
                if host.process.poll() is None:
                    screenshot(host, "variable-failure")
                raise
        proof["passed"] = True
    finally:
        write(output/"variables.json", proof)
    print("PASS", len(proof["actions"]), len(proof["pictures"]), proof.get("total", proof.get("revision")))


if __name__ == "__main__":
    main()
