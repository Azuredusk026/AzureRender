"""Release editor replay for chapter splitting, graph diagnostics and navigation."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import ctypes
import json
import os
from pathlib import Path
import shutil

from graph_input import GraphHost, open_panel
from test_editor_publish_receipt import digest, fill, screenshot, seed_pipeline_cache


def encode(document):
    return (json.dumps(document, ensure_ascii=False, indent=2) + "\n").encode()


def join_copy(project):
    """Make a single-table fixture from the distributed chapters in a disposable copy."""
    assets = project / "assets"
    manifest = assets / "story.azlualibs"
    libraries = json.loads(manifest.read_bytes())
    entry = next(table for table in libraries["tables"] if table["name"] == "story")
    table = assets / "story.azluadata"
    base = json.loads(table.read_bytes())
    story = base["value"]
    assert "nodes" not in story and "chapters" not in story
    for name in entry.pop("modules"):
        assert name.startswith("assets:/")
        path = (assets / name[8:]).resolve(strict=True)
        assert path.is_relative_to(assets)
        part = json.loads(path.read_bytes())["value"]
        for field in ("chapters", "nodes"):
            story.setdefault(field, []).extend(part[field])
    table.write_bytes(encode(base))
    manifest.write_bytes(encode(libraries))
    return table, manifest, story


def translation_kit(host, project, receipt, click, shot, exported, manifest, paths, clean):
    # Export a real, deliberately incomplete translation. All mutations below
    # are confined to this test's copy of the project.
    assets = project / "assets"
    language = assets / "en.azluadata"
    current = language.read_bytes()
    lines = json.loads(current)
    lines["value"]["strings"].pop("line/home")
    lines["value"]["strings"]["line/retired"] = "Keep this translation."
    language.write_bytes(encode(lines))
    click("story.overflow")
    click("story.locale.kit")
    shot("graph-translation-kit")
    click("story.locale.kit.target.en")
    package, = (project / "Translations").glob("*/table.json")
    assert language.read_bytes() == encode(lines)
    language.write_bytes(current)
    kit = package.parent
    descriptor = json.loads(package.read_bytes())
    review = json.loads((kit / "review.json").read_bytes())
    assert review["missing"] == ["line/home"] and review["unmatched"] == {"line/retired": "Keep this translation."}
    assert review["source"] == json.loads(exported.read_bytes())["value"]
    references = [descriptor["asset"], *descriptor["modules"]]
    assert len(references) == len(paths) + 2 and descriptor["name"] == "en"
    assembled = {}
    for ref in references:
        assert ref.startswith("assets:/" + kit.name + "/")
        part = json.loads((kit / Path(ref).name).read_bytes())["value"]
        assert not assembled.keys() & part["strings"].keys()
        assembled.update(part["strings"])
    assert assembled.pop("line/home") == review["source"]["strings"]["line/home"]
    assert assembled == {k: v for k, v in json.loads(current)["value"]["strings"].items() if k != "line/home"}
    receipt["kit"] = dict(table=descriptor, missing=review["missing"], unmatched=list(review["unmatched"]),
                          digests={Path(ref).name: digest(kit / Path(ref).name) for ref in references})
    # Bind the generated files in the scratch manifest. A valid but incorrect
    # placeholder must be diagnosed in the exact translated chapter.
    shutil.copytree(kit, assets / kit.name, ignore=shutil.ignore_patterns("*.json"))
    base = manifest.read_bytes()
    changed = json.loads(base)
    target = next(t for t in changed["tables"] if t["name"] == descriptor["name"])
    target.clear()
    target.update(descriptor)
    manifest.write_bytes(encode(changed))
    assert host.edit("story.check") == clean
    translated = assets / descriptor["modules"][1][8:]
    original = translated.read_bytes()
    assert original.count(b"{signals}") == 1
    translated.write_bytes(original.replace(b"{signals}", b"{reply}"))
    report = host.edit("story.check")
    issue, = [d for d in report["issues"] if d["code"] == "translation-fields"]
    assert issue["node"] == "answer" and issue["field"] == "line/answer"
    assert issue["file"] == descriptor["modules"][1] and issue["severity"] == "warning"
    assert "signals" in issue["message"] and "reply" in issue["message"]
    receipt["kit"]["issue"] = issue
    click("story.overflow")
    click("story.check")
    click("story.issue." + str(report["issues"].index(issue)))
    shot("graph-translation-issue")
    click("story.check.close")
    translated.write_bytes(original.replace(b"{signals}", b"{{reply} {signals} {signals}"))
    assert host.edit("story.check") == clean
    translated.write_bytes(original)
    common = assets / descriptor["modules"][0][8:]
    labels = common.read_bytes()
    common.write_bytes(labels.replace(b"{slot}", b"?"))
    warning, = [i for i in host.edit("story.check")["issues"] if i["code"] == "translation-fields"]
    assert warning["file"] == descriptor["modules"][0] and warning["field"] == "phrase/confirm"
    common.write_bytes(labels)
    # Re-export the newly assembled modules and check the previous files.
    second = host.edit("story.locale.export", locale="en")
    assert second["count"] == receipt["keys"] and second["missing"] == second["unmatched"] == 0
    assert second["modules"] == len(descriptor["modules"])
    new_kit = Path(second["path"]).parent
    assert new_kit != kit and new_kit.parent == kit.parent
    assert {file: digest(new_kit / file) for file in receipt["kit"]["digests"]} == receipt["kit"]["digests"]
    assert {file: digest(kit / file) for file in receipt["kit"]["digests"]} == receipt["kit"]["digests"]
    manifest.write_bytes(base)
    assert host.edit("story.check") == clean


def check_route_filter(host, click, shot, chapter):
    """Exercise the scroll child and verify a filtered row keeps its original port."""
    original = chapter.read_bytes()
    chapter_data = json.loads(original)
    branch = next(row for row in chapter_data["value"]["nodes"] if row["id"] == "answer")
    choices = branch["choices"]
    assert len(choices) == 6
    for index in range(7, 15):
        choices.append(dict(id=f"option-{index}", text=f"channel {index}",
                            next="home" if index == 14 else "relay"))
    try:
        chapter.write_bytes(encode(chapter_data))
        click("story.overflow")
        click("story.source.reload")
        click("story.overflow")
        click("story.check")
        fill(host, "story.check.search", "answer")
        click("story.check.routes")
        fill(host, "story.check.route-filter", "channel 14")
        routes = [k for k in host.workspace()["widgets"] if k.startswith("story.check.route.")]
        assert routes == ["story.check.route.113"], routes
        shot("graph-filtered")
        click(routes[0])
        assert "story.check.route-filter" not in host.workspace()["widgets"]
        click("story.check.locate")
        assert host.edit("workbench.sequence")["node"] == "home"
    finally:
        chapter.write_bytes(original)
    click("story.overflow")
    click("story.source.reload")


def exercise(host, project, receipt, joined):
    table, manifest, book = joined
    initial = table.read_bytes(), manifest.read_bytes()
    widgets = lambda: host.workspace()["widgets"]

    def click(target):
        assert target in widgets(), (target, sorted(widgets()))
        host.click(target)
        receipt["clicks"].append(target)
        assert not host.workspace()["uiErrors"], host.workspace()["uiErrors"]

    def shot(name):
        count = host.query("engine.screenshots")
        path = screenshot(host, name)
        assert host.query("engine.screenshots") == count + 1
        receipt["images"][path.name] = digest(path)

    assert host.edit("story.describe")["document"] == book
    open_panel(host, "story-writing", "story.overflow")
    click("story.overflow")
    click("story.workspace.expand")
    shot("story-workspace")
    selected = host.workspace()["storyGraph"]["node"]
    click("story.graph.fit")
    framed = host.workspace()["storyGraph"]
    assert framed["node"] == selected and 0 < framed["zoom"] <= 1, framed
    controls = widgets()
    x, y, width, height = controls["story.graph"]
    for index in range(1, len(book["nodes"]) + 1):
        left, top, w, h = controls[f"story.graph.node.{index}"]
        assert x <= left < left + w <= x + width and y <= top < top + h <= y + height, index
    receipt["fit"] = dict(nodes=len(book["nodes"]), zoom=framed["zoom"], selected=selected)
    shot("story-fitted")
    assert not host.edit("story.source.status")["watching"]
    click("story.overflow")
    click("story.source.watch")
    assert host.edit("story.source.status")["watching"]
    click("story.overflow")
    shot("story-overflow")
    click("story.source.watch")
    assert not host.edit("story.source.status")["watching"]
    click("story.overflow")
    click("story.source.split")
    after = host.edit("story.describe")
    assert len(after["modules"]) == len(book["chapters"]) and after["document"] == book
    paths = [project / "assets" / name[8:] for name in after["modules"]]
    assert all(p.resolve().is_relative_to(project) for p in paths)
    expected = [digest(p) for p in paths]
    for step in ("Undo", "Redo"):
        click("menu.Edit")
        click("menu." + step)
        if step == "Undo":
            assert (table.read_bytes(), manifest.read_bytes()) == initial and not any(p.exists() for p in paths)
        else:
            assert expected == [digest(p) for p in paths]
    receipt["chapters"] = after["modules"]
    click("story.overflow")
    click("story.locale.export")
    exported, = (project / "Translations").glob("*.azluadata")
    receipt["keys"] = len(json.loads(exported.read_bytes())["value"]["strings"])
    assert receipt["keys"] >= 100
    clean = host.edit("story.check")
    assert clean["nodes"] == clean["reachable"] == len(book["nodes"]) and clean["errors"] == 0, clean
    receipt["clean"] = clean
    translation_kit(host, project, receipt, click, shot, exported, manifest, paths, clean)
    click("story.overflow")
    click("story.check")
    assert "story.check.graph" in widgets()
    click("story.check.fit")
    shot("graph-overview")
    click("story.check.focus")
    initial_node = host.edit("workbench.sequence")["node"]
    fill(host, "story.check.search", "answer")
    click("story.check.routes")
    assert all("story.check.route." + str(100+i) in widgets() for i in range(6))
    shot("graph-routes")
    click("story.check.route.105")
    click("story.check.back")
    click("story.check.routes")
    click("story.check.route.105")
    assert host.edit("workbench.sequence")["node"] == initial_node
    click("story.check.locate")
    assert host.edit("workbench.sequence")["node"] == "relay"
    receipt["sixthChoice"] = "relay"

    chapter = paths[-1]
    translation = project / "assets/en.azluadata"
    before, previous = chapter.read_bytes(), translation.read_bytes()
    draft = json.loads(before)
    voice = next(n for n in draft["value"]["nodes"] if n.get("audio"))
    voice["audio"][0]["entity"] = "missing-recording"
    target = voice["id"]
    next(n for n in draft["value"]["nodes"] if n.get("ending")).pop("ending")
    lang = json.loads(previous)
    strings = lang["value"]["strings"]
    strings.pop("line/" + target)
    strings["line/close"] = "{undeclared_name}"
    chapter.write_bytes(encode(draft))
    translation.write_bytes(encode(lang))
    changed = host.edit("story.check")
    assert changed["reachable"] == len(book["nodes"])
    assert {row["code"] for row in changed["issues"]} >= {
        "missing-audio", "missing-string", "uninitialized", "dead-end"}, changed
    index = next(i for i, row in enumerate(changed["issues"]) if row["code"] == "missing-audio")
    assert changed["issues"][index]["file"] == after["modules"][-1]
    assert host.edit("story.describe")["document"] == book
    receipt["draft"] = changed
    click("story.overflow")
    click("story.check")
    click("story.check.filter.1")
    click("story.issue." + str(index))
    shot("graph-recording")
    click("story.check.locate")
    assert "story.check.graph" not in widgets()
    assert host.edit("workbench.sequence")["node"] == target
    assert chapter.read_bytes() == encode(draft) and translation.read_bytes() == encode(lang)
    receipt["located"] = target
    shot("graph-located")
    click("story.overflow")
    click("story.check")
    chapter.write_bytes(before)
    translation.write_bytes(previous)
    click("story.check.again")
    assert host.edit("story.check") == clean
    assert [digest(p) for p in paths] == expected
    shot("graph-restored")
    skin = project / "assets" / book["skin"]["ui"]
    original = skin.read_bytes()
    action = b'data-action="vn-scene-pause"'
    assert original.count(action) == 1
    skin.write_bytes(original.replace(action, b'data-action="vn-missing-action"'))
    click("story.check.again")
    control = host.edit("story.check")
    assert control["errors"] == 1, control
    issue = control["issues"][0]
    assert issue["file"] == book["skin"]["ui"] and issue["code"] == "missing-action"
    assert issue["field"] == "#vn-scene-pause.data-action" and "vn-missing-action" in issue["message"]
    receipt["control"] = issue
    click("story.issue.0")
    shot("graph-control")
    skin.write_bytes(original)
    click("story.check.again")
    assert host.edit("story.check") == clean
    assert [digest(p) for p in paths] == expected
    click("story.check.close")
    check_route_filter(host, click, shot, paths[0])
    receipt["filteredRoute"] = "home"
    assert host.edit("story.describe")["document"] == book
    assert [digest(p) for p in paths] == expected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--editor", type=Path, required=True)
    parser.add_argument("--source", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    source, editor = args.source.resolve(strict=True), args.editor.resolve(strict=True)
    output = args.output.resolve()
    assert not output.exists() and not output.is_relative_to(source)
    os.environ["AZURERENDER_RESOURCE_ROOT"] = str(output)
    project = output / "剧本与章节"
    shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure", "__pycache__", "Translations"))
    seed_pipeline_cache(project, args.pipeline_cache)
    joined = join_copy(project)
    receipt = dict(passed=False, physicalInput=False, executable=digest(editor), clicks=[], images={})
    try:
        with GraphHost(editor, project / "project.azureproject", output, startup_timeout=66) as host:
            try:
                exercise(host, project, receipt, joined)
            except Exception:
                if host.process.poll() is None:
                    screenshot(host, "graph-failure")
                raise
        receipt["passed"] = True
    finally:
        (output / "graph.json").write_bytes(encode(receipt))
    print("PASS", receipt["chapters"], receipt["keys"], receipt["located"], len(receipt["clicks"]))


if __name__ == "__main__":
    main()
