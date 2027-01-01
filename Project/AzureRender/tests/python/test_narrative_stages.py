"""Replay one graph with both adapters in the editor and Player."""
import engine_paths
import argparse
import json
from pathlib import Path
import time
import uuid

from PIL import Image
from fixtures.player_session import playing
from test_editor_plugins import copy_project
from graph_input import GraphHost, open_panel
from test_editor_publish_receipt import digest, screenshot
from test_story_source_reload import changed_pixels, wait_source


def settle_writes(host):
    # A timeline edit and its inverse both publish a source file. Let the
    # 300 ms content poll finish before submitting a versioned cursor edit.
    start = time.monotonic()
    while True:
        host.frames(4)
        stats = host.workspace()["contentNavigation"]["statistics"]
        elapsed = time.monotonic() - start
        if elapsed >= .35 and not stats["refreshing"]:
            return
        assert elapsed < 10, "Content refresh did not finish"


def pixels(path, box):
    with Image.open(path) as frame:
        return frame.crop(box).convert("RGB")


def overlay(wide, detail):
    # The two binding paths must actually render the caption and button.
    # An empty panel with a successful button event is not a readable overlay.
    caption = (135, 447, 520, 609)
    button = (952, 510, 1120, 608)

    def glyphs(path, bounds):
        image = pixels(path, bounds).convert("L")
        return sum(image.histogram()[208:])

    lines = [glyphs(path, caption) for path in (wide, detail)]
    buttons = [glyphs(path, button) for path in (wide, detail)]
    difference = changed_pixels(pixels(wide, caption), pixels(detail, caption))
    checks = {"lines": lines, "buttons": buttons, "updated": difference}
    assert min(lines) > 100 and min(buttons) > 100 and difference > 100, checks
    return checks


def camera(mode, current, close):
    if mode == "space":
        assert current["camera"] == ("camera-b" if close else "camera-a"), current
    keys = [key["handler"] for key in current["actions"]]
    expected = ["stage.transform", "stage.camera", "stage.play"] if close else ["stage.camera"]
    assert keys == expected, current


def capture(host, label, which, receipt, *, keep_pointer=False):
    workspace = host.workspace()
    assert not workspace["uiErrors"], workspace
    rect = workspace["image"]
    x, y, w, h = (round(rect[k]) for k in ("x", "y", "width", "height"))
    box = x + 10, y + 55, x + w - 10, y + h - 10
    name = screenshot(host, label + "-" + which, keep_pointer=keep_pointer)
    receipt.setdefault("captures", {})[which] = {"file": name.name, "sha256": digest(name), "bounds": box}
    return pixels(name, box)


def edit(binary, project, mode, out, receipt):
    source = project.parent / "assets/shared.azluadata"
    original = source.read_bytes()
    level = project.parent / "assets" / (mode + ".azurelevel")
    authored = digest(level)
    label = "stage-" + uuid.uuid4().hex[:10]
    with GraphHost(binary, project, out / "editor", startup_timeout=73) as host:
        open_panel(host, "story-writing", "story.mode.timeline")
        status = host.edit("story.source.status")
        assert status["bound"] and not status["diagnostic"], status
        report = host.edit("story.check")
        assert not report["errors"] and report["reachable"] == 3, report

        def seek(node, seconds):
            host.edit("workbench.sequence.seek", node=node, seconds=seconds)
            host.frames()
            state = host.edit("workbench.sequence")
            assert state["node"] == node and state["seconds"] == seconds and not state["error"], state
            return state["current"]

        def snap(which):
            return capture(host, label, which, receipt)

        host.click("story.mode.timeline")
        first = seek("wide", 0)
        camera(mode, first, False)
        wide = snap("wide")
        last = seek("close", .75)
        camera(mode, last, True)
        detail = snap("detail")
        assert seek("wide", 0) == first
        assert seek("close", .75) == last
        assert source.read_bytes() == original and digest(level) == authored
        command = json.loads(original)["value"]["nodes"][1]["cues"][2]
        host.edit("story.timeline.key", node="close", lane="cue:Play", action="move", index=0,
                  time=.9, expected=command)
        assert json.loads(source.read_bytes())["value"]["nodes"][1]["cues"][2]["time"] == .9
        assert len(host.edit("workbench.sequence")["current"]["actions"]) == 2
        host.click("menu.Edit")
        host.click("menu.Undo")
        assert source.read_bytes() == original and digest(level) == authored
        assert host.edit("workbench.sequence")["current"] == last
        # Repeat through real pointer input. During the drag only the
        # projected document changes. Release publishes a single history item.
        lane = "story.timeline.cue:Play"
        layout = host.workspace()["widgets"]
        keys = {"story.timeline.cue:" + kind + ".0" for kind in ("Play", "Place", "Shot")}
        if receipt["presets"]:
            pages = [sorted(keys.intersection(layout))]
            host.click("story.timeline.page")
            host.click("story.timeline.page.1")
            layout = host.workspace()["widgets"]
            pages.append(sorted(keys.intersection(layout)))
            assert all(pages) and set().union(*pages) == keys and not set(pages[0]).intersection(pages[1]), pages
            receipt["lanePages"] = pages
            if lane + ".0" not in layout:
                host.click("story.timeline.page")
                host.click("story.timeline.page.0")
                layout = host.workspace()["widgets"]
        else:
            assert keys.issubset(layout), layout.keys()
        width = layout[lane + ".lane"][2]
        for part, offset, down in ((".0", 0, False), (".0", 0, True),
                                   (".lane", .4 * width, True), (".lane", .4 * width, False)):
            host.call("input", event=dict(action="mouse", target=lane + part, offset=[offset, 0], down=down))
            host.frames(3)
            if down:
                assert source.read_bytes() == original
                if part == ".lane":
                    cursor = host.workspace()["storyTimeline"]
                    sampled = host.edit("workbench.sequence")
                    assert abs(cursor["seconds"] - .9) < .012, cursor
                    assert sampled["seconds"] == sampled["current"]["actions"][-1]["time"] == cursor["seconds"]
                    receipt["drag"] = cursor["seconds"]
        moved = json.loads(source.read_bytes())["value"]["nodes"][1]["cues"][2]
        assert moved == dict(command, time=receipt["drag"]), moved
        settle_writes(host)
        assert len(seek("close", .75)["actions"]) == 2
        inspector = host.workspace()["storyTimeline"]
        assert inspector["lane"] == "cue:Play" and inspector["seconds"] == .75, inspector
        assert inspector["selectedSeconds"] == moved["time"], inspector
        receipt["selection"] = {"cursor": inspector["seconds"], "key": inspector["selectedSeconds"]}
        retimed = snap("retimed")
        # workbench.sequence.seek records a separate cursor transaction.
        # Its inverse must preserve the retimed key and restore the release point.
        host.click("menu.Edit")
        host.click("menu.Undo")
        cursor = host.edit("workbench.sequence")
        assert cursor["seconds"] == receipt["drag"], cursor
        assert json.loads(source.read_bytes())["value"]["nodes"][1]["cues"][2] == moved
        host.click("menu.Edit")
        host.click("menu.Undo")
        assert source.read_bytes() == original and digest(level) == authored
        settle_writes(host)
        assert seek("close", .75) == last
        restored = snap("restored")
        receipt.update(motion=changed_pixels(detail, retimed), drift=changed_pixels(detail, restored))
        assert receipt["motion"] > 250 and receipt["drift"] < max(24, receipt["motion"] // 100), receipt
        receipt.update(first=first, last=last, level=authored, changed=changed_pixels(wide, detail))
        assert receipt["changed"] > 100, receipt


def legacy_base(assets):
    # Carry the existing project skin, cast and camera preset into the shared
    # graph. Only the managed copy is edited. A tween and a stage action on
    # the same rectangle must compose, including opacity and relative scale.
    source = assets / "shared.azluadata"
    data = json.loads(source.read_bytes())
    graph = data["value"]
    legacy = json.loads((assets / "legacy.azluadata").read_bytes())["value"]
    for key in ("skin", "cast", "presets"):
        graph[key] = legacy[key]
    start = ["pose", "cube", 10, 8, 0.5, 1, 0]
    finish = ["pose", "cube", 26, 19, 0.625, 0.8, 0]
    graph["presets"]["still"].append(start)
    for node in graph["nodes"]:
        node["preset"] = "still"
    graph["nodes"][1]["tracks"] = [dict(start=0, end=0.5, **{"from": start}, to=finish)]
    source.write_text(json.dumps(data, indent=2), encoding="utf-8")


def checkpoint(profile):
    slots = list(profile.glob("project-*/save-narrative2-*.json"))
    assert len(slots) == 1, slots
    payload = json.loads(slots[0].read_bytes())["payload"]
    assert payload["version"] == 2 and payload["scope"] == dict(
        director="director", program="positions", slot="manual"), payload
    state = payload["checkpoint"]
    assert not state["work"] and not state["signals"] and not state["invocations"], state
    story = state["story"]
    frame, = story["frames"]
    assert set(frame) == {"position", "time", "consumed", "payload", "prelude"}
    assert frame["position"]["node"] == "close" and frame["time"] >= .75, frame
    return dict(slot=slots[0].name, sha256=digest(slots[0]), seconds=frame["time"])


def play(binary, project, mode, out, receipt, *, profile=None, previous=None, save=False):
    level = "assets:/" + mode + ".azurelevel"
    client = []
    profile = profile or out / "profile"
    with playing(binary, project, binary.parent, profile, out / "player", level_reference=level,
                 on_ready=lambda _, call: client.append(call), expected_audio_starts=0,
                 startup_timeout=65) as (click, press, _, snap):
        call = client[0]

        def query(name):
            return json.loads(call("query", name=name))

        def sample():
            state = query("game.state")
            assert state["levelReference"] == level and not state["scriptErrors"] and not state["presentationErrors"]
            if mode == "space":
                cube = next(row for row in state["animations"] if row["node"] == "cube")
                return dict(camera=state["camera"], clip=cube["clip"], time=cube["time"], revision=state["levelRevision"])
            board = query("render.layered2d")
            assert board["active"] and board["source"] == "runtime", board
            return dict(camera=board["camera"], cube=board["poses"].get("cube"), revision=state["levelRevision"],
                        seconds=board["seconds"])

        first = sample()
        wide = snap("wide.png")
        if previous:
            assert checkpoint(profile) == previous
            click("vn-load")
            receipt["loaded"] = previous
        else:
            click("vn-next")
        deadline = time.monotonic() + 12
        while True:
            call("wait-frames", frames=4)
            last = sample()
            if mode == "space":
                if last["clip"] == 1 and last["time"] >= .50 and last["camera"] == [1, 0, 5]:
                    break
            elif last["cube"] and last["seconds"] >= .75:
                break
            assert time.monotonic() < deadline, (first, last)
        assert first["revision"] == last["revision"]
        if mode == "flat":
            assert first["camera"] == [0, 0] and last["camera"] == [8, 0], (first, last)
            base = receipt["presets"]
            if base:
                assert first["cube"]["offset"] == [10, 8] and first["cube"]["opacity"] == 0.5
            assert abs(last["cube"]["offset"][0] - (142 if base else 116)) < .001
            assert abs(last["cube"]["offset"][1] + (30.3 if base else 49.3)) < .01
            assert abs(last["cube"]["scale"] - (.944 if base else 1.18)) < .001
            assert last["cube"]["opacity"] == (.625 if base else 1)
        else:
            assert first["camera"] == [0, 0, 7] and first["clip"] == 0, first
        detail = snap("detail.png")
        # Keep the comparison above the dialogue to isolate scene pixels.
        bounds = (8, 36, 1272, 422)
        receipt.update(first=first, last=last, wide=digest(wide), detail=digest(detail),
                       bounds=bounds, changed=changed_pixels(pixels(wide, bounds), pixels(detail, bounds)))
        assert receipt["changed"] > 500, receipt
        receipt["overlay"] = overlay(wide, detail)
        if previous:
            assert checkpoint(profile) == previous, "Load rewrote the source checkpoint"
        if save:
            click("vn-save")
            call("wait-frames", frames=5)
            receipt["saved"] = checkpoint(profile)
            if previous:
                assert receipt["saved"]["slot"] == previous["slot"]
                assert receipt["saved"]["seconds"] > previous["seconds"]
        click("vn-next")
        after = sample()
        assert after["revision"] == first["revision"] and after["camera"] == first["camera"], after
        if receipt["presets"]:
            assert after["cube"] == first["cube"], after
        snap("end.png")
    assert "No font face defined" not in (out / "player/stderr.log").read_text(encoding="utf-8")


def tabs(binary, project, mode, out, receipt):
    """Two open levels share the graph on disk and keep independent cursors."""
    other = "space" if mode == "flat" else "flat"
    source = project.parent / "assets/shared.azluadata"
    original = source.read_bytes()
    key = json.loads(original)["value"]["nodes"][1]["cues"][2]
    levels = {name: source.parent / (name + ".azurelevel") for name in (mode, other)}
    baseline = {name: digest(file) for name, file in levels.items()}
    label = "stage-" + uuid.uuid4().hex[:10]
    with GraphHost(binary, project, out / "editor", startup_timeout=73) as host:
        open_panel(host, "story-writing", "story.mode.timeline")
        host.click("story.mode.timeline")

        def sample(name, seconds):
            host.edit("workbench.sequence.seek", node="close", seconds=seconds)
            host.frames(5)
            state = host.edit("workbench.sequence")
            assert not state["error"] and state["seconds"] == seconds and state["node"] == "close", state
            assert Path(host.edit("story.describe")["path"]).samefile(source)
            camera(name, state["current"], True)
            return state["current"]

        def activate(name):
            host.click("document.tab." + name + ".azurelevel")
            host.frames(5)
            state = host.workspace()
            assert len(state["documents"]) == 2 and state["document"]["documentId"] == ids[name]
            assert not state["uiErrors"] and state["plugins"] == ["narrative"], state["uiErrors"]

        def reload_after(before):
            status = wait_source(host, lambda row: row["generation"] > before["generation"])
            assert status["watching"] and not status["diagnostic"] and status["rejected"] == before["rejected"], status
            assert host.edit("story.check")["errors"] == 0
            return status

        # Keep the pointer down while switching documents through the real
        # document command. Only the abandoned sample should be discarded.
        accepted = sample(mode, key["time"])
        ids = {mode: host.workspace()["document"]["documentId"]}
        lane = "story.timeline.cue:Play"
        width = host.workspace()["widgets"][lane + ".lane"][2]
        for part, dx, pressed in ((".0", 0, False), (".0", 0, True), (".lane", .4 * width, True)):
            host.call("input", event=dict(action="mouse", target=lane + part, offset=[dx, 0], down=pressed))
            host.frames(3)
        pending = host.edit("workbench.sequence")
        assert abs(pending["seconds"] - .9) < .012 and source.read_bytes() == original, pending
        assert pending["current"]["actions"][-1]["time"] == pending["seconds"]
        capture(host, label, "held", receipt, keep_pointer=True)
        assert host.edit("workbench.sequence") == pending and source.read_bytes() == original
        host.edit("document.open", path="assets:/" + levels[other].name)
        host.frames(8)
        host.call("input", event=dict(action="mouse", target="viewport.image", offset=[0, 0], down=False))
        host.frames(3)
        ids[other] = host.workspace()["document"]["documentId"]
        assert ids[mode] != ids[other]
        assert source.read_bytes() == original, "Changing document committed the unfinished drag"
        second = sample(other, .75)
        before = host.edit("story.source.status")
        detail = capture(host, label, "before", receipt)

        activate(mode)
        returned = host.edit("workbench.sequence")
        assert returned["seconds"] == key["time"] and returned["current"] == accepted, returned
        assert source.read_bytes() == original
        first = sample(mode, .5)
        activate(other)
        assert host.edit("workbench.sequence")["current"] == second
        activate(mode)
        assert host.edit("workbench.sequence")["seconds"] == .5
        assert host.edit("workbench.sequence")["current"] == first
        host.edit("story.timeline.key", node="close", lane="cue:Play", action="move", index=0,
                  time=.9, expected=key)
        changed = digest(source)
        assert changed != receipt["graph"]
        host.frames(5)
        capture(host, label, "edited", receipt)

        activate(other)
        moved = reload_after(before)
        state = host.edit("workbench.sequence")
        assert state["seconds"] == .75 and len(state["current"]["actions"]) == 2, state
        retimed = capture(host, label, "reloaded", receipt)
        activate(mode)
        host.click("menu.Edit")
        host.click("menu.Undo")
        assert source.read_bytes() == original
        assert host.edit("workbench.sequence")["current"] == first
        activate(other)
        restored = reload_after(moved)
        assert host.edit("workbench.sequence")["current"] == second
        same = capture(host, label, "restored", receipt)
        motion = changed_pixels(detail, retimed)
        drift = changed_pixels(detail, same)
        assert motion > 250 and drift < max(24, motion // 100), (motion, drift)
        assert {name: digest(file) for name, file in levels.items()} == baseline
        receipt.update(changed=motion, motion=motion, drift=drift, edited=changed, tabs={
            "documents": ids, "levels": baseline, "times": {mode: .5, other: .75},
            "interruptedDrag": [pending["seconds"], returned["seconds"]],
            "generations": [row["generation"] for row in (before, moved, restored)]})


def exchange(binary, project, mode, out, receipt):
    """Only the startup scene changes between independent Player sessions."""
    other = "space" if mode == "flat" else "flat"
    manifest = project.read_bytes()
    descriptor = json.loads(manifest)
    sessions = receipt["exchange"] = []
    previous = None
    for index, stage in enumerate([mode, other, mode]):
        folder = out / f"step-{index}-{stage}"
        folder.mkdir()
        descriptor["startupScene"] = "assets:/" + stage + ".azurelevel"
        project.write_text(json.dumps(descriptor, indent=2), encoding="utf-8")
        record = {"mode": stage, "presets": False, "folder": folder.name}
        play(binary, project, stage, folder, record, profile=out / "common",
             previous=previous, save=index < 2)
        assert digest(project.parent / "assets/shared.azluadata") == receipt["graph"]
        assert digest(project.parent / "assets/actions.azluadata") == receipt["commands"]
        sessions.append(record)
        previous = record.get("saved")
    assert project.read_bytes() == manifest
    receipt["changed"] = sum(row["changed"] for row in sessions)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=Path, default=engine_paths.ROOT / "examples/narrative")
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--host", choices=("editor", "player"), required=True)
    parser.add_argument("--mode", choices=("flat", "space"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--presets", action="store_true", help="Combine a v2 layered preset and stage cues")
    parser.add_argument("--exchange", action="store_true", help="Save, change stage, resume, then return")
    parser.add_argument("--tabs", action="store_true", help="Retiming and hot reload across open level tabs")
    args = parser.parse_args()
    if args.tabs and (args.host != "editor" or args.presets):
        parser.error("--tabs requires the shared graph in the editor")
    if args.exchange and (args.host != "player" or args.presets):
        parser.error("--exchange requires the shared graph in Player")
    if args.presets and args.mode != "flat":
        parser.error("--presets needs --mode flat")
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    project = copy_project(args.project.resolve(), out / "舞台", ["narrative"])
    if args.presets:
        legacy_base(project.parent / "assets")
    descriptor = json.loads(project.read_bytes())
    descriptor["startupScene"] = "assets:/" + args.mode + ".azurelevel"
    project.write_text(json.dumps(descriptor, indent=2), encoding="utf-8")
    binary = args.binary.resolve()
    receipt = {"host": args.host, "mode": args.mode, "binary": digest(binary), "presets": args.presets,
               "graph": digest(project.parent / "assets/shared.azluadata"),
               "commands": digest(project.parent / "assets/actions.azluadata")}
    run = {"editor": tabs if args.tabs else edit, "player": exchange if args.exchange else play}[args.host]
    run(binary, project, args.mode, out, receipt)
    assert digest(binary) == receipt["binary"]
    (out / "stages.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print(args.host, args.mode, "checked", receipt["changed"], "scene pixels")


if __name__ == "__main__":
    main()
