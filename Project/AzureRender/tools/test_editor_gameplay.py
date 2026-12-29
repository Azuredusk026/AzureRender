"""Verify project gameplay bindings and a real graph edit in the running editor."""

import argparse
import json
from pathlib import Path
import uuid

from editor_test_host import EditorHost
from test_editor_plugins import copy_project
from test_editor_publish_receipt import digest, fill, screenshot
from narrative_playback import EditorPlayback
from test_story_source_reload import wait_source


def replace(path, data):
    candidate = path.with_suffix(".new")
    candidate.write_text(json.dumps(data, ensure_ascii=False, indent=2), encoding="utf-8")
    candidate.replace(path)


def reload_bindings(host, path, proof):
    source = host.edit("story.source.status")
    assert source["watching"] and source["bound"], source
    initial = json.loads(path.read_bytes())
    prior = host.edit("story.describe")["document"]
    schema = initial["value"]["modules"][0]
    old = schema["node"]
    schema["node"] = "absent"
    replace(path, initial)
    rejected = wait_source(host, lambda row: row["rejected"] > source["rejected"])
    assert rejected["generation"] == source["generation"] and "absent" in rejected["diagnostic"], rejected
    report = host.edit("story.check")
    assert report["errors"] and any("absent" in str(issue) for issue in report["issues"]), report
    assert host.edit("story.describe")["document"] == prior
    schema["node"] = old
    # A valid change recovers without replacing the graph or restarting.
    schema["reads"].reverse()
    replace(path, initial)
    mounted = wait_source(host, lambda row: row["generation"] > source["generation"])
    assert not mounted["diagnostic"] and host.edit("story.describe")["document"] == prior, mounted
    report = host.edit("story.check")
    assert not report["warnings"] and not report["errors"] and report["reachable"] == 7, report
    proof.update(rejected=rejected["diagnostic"], recovered=mounted["generation"], check=report)


def change_price(host, graph, capture, proof):
    def history(command):
        host.click("menu.Edit")
        host.click("menu." + command)

    # No binary or script changes. Add a project command backed by the
    # existing handler, return to the standard offer on the cancel output.
    schema = graph.parent / "shop-commands.azluadata"
    before = host.edit("story.source.status")
    catalog = json.loads(schema.read_bytes())
    commands = catalog["value"]["commands"]
    variant = dict(next(row for row in commands if row["id"] == "Trade"))
    variant.update(id="IntroPrice", title="First offer", category="Offer", color="#e5a858")
    commands.append(variant)
    replace(schema, catalog)
    wait_source(host, lambda row: row["generation"] > before["generation"])
    assert host.edit("story.command.list") == catalog["value"]
    host.click("story.workspace.expand")
    fill(host, "story.graph.search", "intro")
    assert host.edit("workbench.sequence")["node"] == "intro"
    host.click("story.command.add")
    host.click("story.command.create.IntroPrice")
    key = host.edit("workbench.sequence")["node"]
    assert key not in ("intro", "shop")
    host.click("story.command.output.paid")
    host.click("story.command.target.paid.receipt.in")
    original = graph.read_bytes()
    fill(host, "story.command.param.price", "1")
    host.click("story.command.apply")
    changed = graph.read_bytes()
    shop = next(row for row in json.loads(changed)["value"]["nodes"] if row["id"] == key)
    assert shop["command"] == {"type": "IntroPrice", "params": {"item": "Key", "price": 1},
                               "routes": {"paid": {"next": "receipt", "input": "in"},
                                          "cancel": {"next": "shop", "input": "enter"}}}, shop
    proof.update(added=shop, catalog=digest(schema))
    capture("price")
    history("Undo")
    assert graph.read_bytes() == original
    history("Redo")
    assert graph.read_bytes() == changed
    report = host.edit("story.check")
    assert report["errors"] == 0 and report["reachable"] == 8, report
    host.click("story.workspace.expand")
    return changed


def play(host, capture, proof):
    player = EditorPlayback(host, "assets:/shop.azurelevel", proof)
    offer = proof["added"]["id"]
    player.expect("intro", False, coins=5, prepared=True)
    player.expect(offer, True, "vn-next", coins=5)
    player.expect(offer, True, "trade-select", coins=5)
    capture("await")
    player.expect("ping", False, "trade-signal", events=1, coins=5)
    player.expect(offer, True, "vn-next", coins=5)
    player.expect("paid", False, "trade-buy", coins=4, notices=1, owned=True)
    capture("paid")
    player.expect("used", False, "option-1", coins=4, owned=False)
    player.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parents[1] / "examples/narrative")
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    project = copy_project(args.project.resolve(), out / "玩法", ["narrative"])
    data = json.loads(project.read_bytes())
    data["startupScene"] = "assets:/shop.azurelevel"
    replace(project, data)
    assets = project.parent / "assets"
    graph = assets / "shop.azluadata"
    program = args.executable.resolve()
    prefix = "trade-" + uuid.uuid4().hex[:8]
    proof = dict(editor=digest(program), captures={}, original=digest(graph))
    with EditorHost(program, project, out / "edit", startup_timeout=65) as host:
        def capture(label):
            assert not host.workspace()["uiErrors"]
            file = screenshot(host, prefix + "-" + label)
            proof["captures"][label] = dict(file=file.name, sha256=digest(file))

        host.click("tab.story-writing")
        reload_bindings(host, assets / "shop-gameplay.azluadata", proof)
        changed = change_price(host, graph, capture, proof)
        play(host, capture, proof)
        assert graph.read_bytes() == changed
    assert digest(program) == proof["editor"]
    proof["edited"] = digest(graph)
    replace(out / "editor-gameplay.json", proof)
    print("Verified gameplay manifest rejection and recovery, price edit, history and the same-scene runtime")


if __name__ == "__main__":
    main()
