"""Replay one graph with both adapters in the editor and Player."""
import argparse
import json
from pathlib import Path
import time
import uuid

from PIL import Image
from npr_room.test_notes_player import playing
from test_editor_plugins import copy_project
from editor_test_host import EditorHost
from test_editor_publish_receipt import digest, screenshot
from test_story_source_reload import changed_pixels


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


def edit(binary, project, mode, out, receipt):
    source = project.parent / "assets/shared.azluadata"
    original = source.read_bytes()
    level = project.parent / "assets" / (mode + ".azurelevel")
    authored = digest(level)
    label = "stage-" + uuid.uuid4().hex[:10]
    with EditorHost(binary, project, out / "editor", startup_timeout=73) as host:
        host.click("tab.story-writing")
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
            workspace = host.workspace()
            assert not workspace["uiErrors"], workspace
            rect = workspace["image"]
            x, y, w, h = (round(rect[k]) for k in ("x", "y", "width", "height"))
            box = x + 10, y + 55, x + w - 10, y + h - 10
            name = screenshot(host, label + "-" + which)
            receipt.setdefault("captures", {})[which] = {"file": name.name, "sha256": digest(name), "bounds": box}
            return pixels(name, box)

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
        assert all("story.timeline.cue:" + kind + ".0" in layout for kind in ("Play", "Place", "Shot"))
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
        assert len(seek("close", .75)["actions"]) == 2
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
        assert seek("close", .75) == last
        restored = snap("restored")
        receipt.update(motion=changed_pixels(detail, retimed), drift=changed_pixels(detail, restored))
        assert receipt["motion"] > 250 and receipt["drift"] < max(24, receipt["motion"] // 100), receipt
        receipt.update(first=first, last=last, level=authored, changed=changed_pixels(wide, detail))
        assert receipt["changed"] > 100, receipt


def play(binary, project, mode, out, receipt):
    level = "assets:/" + mode + ".azurelevel"
    client = []
    with playing(binary, project, binary.parent, out / "profile", out / "player", level_reference=level,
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
            return dict(camera=board["camera"], cube=board["poses"].get("cube"), revision=state["levelRevision"])

        first = sample()
        wide = snap("wide.png")
        click("vn-next")
        deadline = time.monotonic() + 12
        while True:
            call("wait-frames", frames=4)
            last = sample()
            if mode == "space":
                if last["clip"] == 1 and last["time"] >= .50 and last["camera"] == [1, 0, 5]:
                    break
            elif last["cube"] and last["cube"]["scale"] > 1.179:
                break
            assert time.monotonic() < deadline, (first, last)
        assert first["revision"] == last["revision"]
        if mode == "flat":
            assert first["camera"] == [0, 0] and last["camera"] == [8, 0], (first, last)
            assert abs(last["cube"]["offset"][0]-116) < .001
            assert abs(last["cube"]["offset"][1]+49.3) < .01
        else:
            assert first["camera"] == [0, 0, 7] and first["clip"] == 0, first
        detail = snap("detail.png")
        # Keep the comparison above the dialogue to isolate scene pixels.
        bounds = (8, 36, 1272, 422)
        receipt.update(first=first, last=last, wide=digest(wide), detail=digest(detail),
                       bounds=bounds, changed=changed_pixels(pixels(wide, bounds), pixels(detail, bounds)))
        assert receipt["changed"] > 500, receipt
        receipt["overlay"] = overlay(wide, detail)
        click("vn-next")
        after = sample()
        assert after["revision"] == first["revision"] and after["camera"] == first["camera"], after
        snap("end.png")
    assert "No font face defined" not in (out / "player/stderr.log").read_text(encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--project", type=Path, default=Path(__file__).resolve().parents[1] / "examples/narrative")
    parser.add_argument("--binary", type=Path, required=True)
    parser.add_argument("--host", choices=("editor", "player"), required=True)
    parser.add_argument("--mode", choices=("flat", "space"), required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    out = args.output.resolve()
    out.mkdir(parents=True, exist_ok=False)
    project = copy_project(args.project.resolve(), out / "舞台", ["narrative"])
    descriptor = json.loads(project.read_bytes())
    descriptor["startupScene"] = "assets:/" + args.mode + ".azurelevel"
    project.write_text(json.dumps(descriptor, indent=2), encoding="utf-8")
    binary = args.binary.resolve()
    receipt = {"host": args.host, "mode": args.mode, "binary": digest(binary),
               "graph": digest(project.parent / "assets/shared.azluadata"),
               "commands": digest(project.parent / "assets/actions.azluadata")}
    {"editor": edit, "player": play}[args.host](binary, project, args.mode, out, receipt)
    assert digest(binary) == receipt["binary"]
    (out / "stages.json").write_text(json.dumps(receipt, indent=2), encoding="utf-8")
    print(args.host, args.mode, "checked", receipt["changed"], "scene pixels")


if __name__ == "__main__":
    main()
