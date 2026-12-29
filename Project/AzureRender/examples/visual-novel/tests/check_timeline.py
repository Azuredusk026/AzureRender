"""Exercise the production Story Timeline with editor mouse input, then reopen the edited project."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time
from types import SimpleNamespace

from PIL import Image, ImageChops
SAMPLE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SAMPLE.parents[1] / "tools"))
from workbench_host import digest, editor, prepare, read, require, write_json

PREFIX = "story.timeline."
RULER = PREFIX + "ruler"


def picture(client, name):
    require("viewport.hud" not in client.workspace()["widgets"], "Timing HUD would invalidate the scene comparison")
    return client.capture(name)


def compare_viewports(before, after):
    require(before.size == after.size, ("Viewport resized", before.size, after.size))
    red, green, blue = ImageChops.difference(before, after).split()
    error = ImageChops.lighter(red, ImageChops.lighter(green, blue))
    return dict(pixels=sum(error.histogram()[1:]), peak=error.getextrema()[1],
                bounds=error.getbbox(), size=before.size)


def select(client, node):
    client.click("tab.story-writing")
    client.click("story.mode.timeline")
    client.click("story.node")
    client.click("story.node."+node)
    client.frames()
    ws = client.workspace()
    write_json(client.out / "timeline-layout.json", ws)
    require(RULER in ws["widgets"], "Timeline ruler is absent")
    for lane in ("camera", "pose", "expression", "transition", "audio"):
        require(PREFIX + lane + ".lane" in ws["widgets"], lane)


def scrub(client, fraction):
    width = client.workspace()["widgets"][RULER][2]
    client.click(RULER, offset=[round((fraction - .5) * width), 0])
    state = json.loads(client.query("render.layered2d"))
    state.pop("frame")  # The host frame counter is independent of the story clock.
    return state


def exercise(client, proof, source):
    def line():
        return next(n for n in read(source)["value"]["nodes"] if n["id"] == "signal")

    def keys(lane):
        value = line()
        if lane == "transition":
            return [value["transitionEffect"]] if "transitionEffect" in value else []
        if lane == "audio":
            return value.get(lane, [])
        return value["timeline"].get(lane, [])

    def drag(lane, index, target, suffix=None, cancel=False):
        widget = PREFIX + lane + "." + (suffix or str(index))
        ws = client.workspace()["widgets"]
        x, y, w, h = ws[widget]
        a, b, width, height = ws[RULER]
        anchor = a + width/2
        origin = x + w/2
        row = round(y + h/2 - b - height/2)
        mouse = lambda pos, held: client.input("mouse", target=RULER, down=held,
                                               offset=[round(pos-anchor), row])
        before = digest(source)
        original = keys(lane)
        stop = a + target * width
        mouse(origin, True)
        mouse((origin + stop)/2, True)
        first = json.loads(client.query("render.layered2d"))
        mouse(stop, True)
        state = json.loads(client.query("render.layered2d"))
        require(abs(state["seconds"]-target) < .005 and abs(state["seconds"]-first["seconds"]) > .005, (lane, first, state))
        require(before == digest(source), "Dragging published an intermediate file")
        if cancel:
            client.input("key", key="Escape", down=True)
            client.input("key", key="Escape", down=False)
            mouse(stop, False)
            actual = json.loads(client.query("render.layered2d"))
            require(before == digest(source) and keys(lane) == original, "Escape published a drag")
            require(abs(actual["seconds"] - original[index]["time"]) < .00001 and
                    actual["camera"] == original[index]["offset"], "Escape retained the in-memory draft")
            proof["cancelled"] = widget
            return
        if lane == "camera":
            require(state["camera"] == [9, 3], ("Camera key was not resampled in preview", state))
            client.call("screenshot", label="timeline-dragging")
            client.frames()
            path = client.out/"captures"/"timeline-dragging.png"
            proof["captures"]["timeline-dragging"] = {"sha256":digest(path)}
            # Check the actual color bar on both sides of the old key. A
            # moving diamond alone can leave a gap in the preceding span.
            with Image.open(path) as pixels:
                def color(f):
                    return list(pixels.getpixel((round(a+width*f), round(y+h/2)))[:3])
                empty, segment, extension = color(.33), color(.73), color(.82)
            require(segment != empty and extension == segment, (empty, segment, extension))
            proof["cameraSpan"] = dict(background=empty, original=segment, extension=extension)
        elif lane == "pose":
            for actor_layer in ("coat", "face"):
                pose = state["poses"][actor_layer]
                require(pose["offset"] == [38, -4] and abs(pose["scale"] - 1.03) < .00001, (actor_layer, pose))
        elif lane == "expression":
            require(state["poses"]["face"]["variant"] == 2, ("Pose lost the expression switch", state))
        elif lane == "audio" and suffix:
            current = client.edit("workbench.sequence")["current"]["audio"]
            require(original[index]["entity"] not in current, ("Expired clip active during resize", current))
        elif lane == "audio":
            cue = client.edit("workbench.sequence")["current"]["audio"][original[index]["entity"]]
            require(abs(cue["start"] - state["seconds"]) < .00001, ("Stale preview cue", cue, state))
        elif suffix == "end":
            require(state.get("transition", {}).get("progress", 1) > .99999, ("End did not move", state))
        else:
            require(state["transition"]["progress"] == 0, ("Start did not move", state))
        mouse(stop, False)
        client.frames()
        moved = keys(lane)
        require(before != digest(source) and len(original) == len(moved), ("No key edit", widget, original, moved))
        event = moved[index]
        at = event.get("time", event.get("start", 0))
        if suffix and suffix.endswith("end"):
            at += event["duration"]
        require(abs(target-at) < .005, (widget, target, event))
        after = digest(source)
        client.edit("history.undo")
        client.frames()
        require(digest(source) == before and keys(lane) == original, "One undo did not restore " + widget)
        client.edit("history.redo")
        client.frames()
        require(digest(source) == after and keys(lane) == moved, "Redo did not reapply " + widget)
        proof["drags"][widget] = {"from":original[index], "to":event, "heldSeconds":state["seconds"],
                                  "undoRedo":True, "deferredWrite":True}

    select(client, "signal")
    initial = digest(source)
    # A workbench selection must not be overwritten by the open story panel.
    client.edit("workbench.sequence.seek", node="pan", seconds=.5)
    client.frames()
    other = client.workspace()["storyTimeline"]
    require(other["node"] == "pan" and other["seconds"] == .5, other)
    require(json.loads(client.query("render.layered2d"))["camera"][0] == 40, other)
    client.edit("workbench.sequence.seek", node="signal", seconds=.78)
    client.frames()
    proof["workbench"] = client.workspace()["storyTimeline"]
    require(proof["workbench"]["node"] == "signal" and proof["workbench"]["seconds"] == .78,
            proof["workbench"])
    scrub(client, .78)
    client.capture("timeline-overview")
    drag("camera", 1, .86)
    drag("pose", 1, .84)
    drag("expression", 1, .69)
    drag("audio", 0, .54)
    client.click(PREFIX+"source")
    client.click(PREFIX+"source.last-train")
    drag("audio", 1, .72)
    client.capture("timeline-score")
    drag("audio", 1, .92, "1.end")
    clipped = digest(source)
    client.click(PREFIX+"audio.1")
    client.click(PREFIX+"edit")
    client.click(PREFIX+"property.channel")
    client.click(PREFIX+"property.channel.voice")
    client.capture("timeline-audio-inspector")
    require(clipped == digest(source), "Channel changed before Apply")
    client.click(PREFIX+"apply")
    cue = keys("audio")[1]
    require(cue["channel"] == "voice" and .18 < cue["duration"] < .22, cue)
    # Changing the channel preserves the clip end. The authored score is
    # restored for the transport and reopen comparison.
    scrub(client, .84)
    require("last-train" in client.edit("workbench.sequence")["current"]["audio"], "Early clip end")
    scrub(client, .95)
    require("last-train" not in client.edit("workbench.sequence")["current"]["audio"], "Late clip end")
    proof["audioWindow"] = cue
    client.edit("history.undo")
    client.frames()
    require(digest(source) == clipped, "Channel undo damaged duration")
    client.capture("timeline-audio-window")
    client.click(PREFIX+"source")
    client.click(PREFIX+"source.signal-relay")
    drag("transition", 0, .08)
    drag("transition", 0, .62, "end")
    require(digest(source) != initial, "Timeline did not change the project")
    drag("camera", 1, .74, cancel=True)
    saved = digest(source)
    client.click(PREFIX+"transition.0")
    client.click(PREFIX+"edit")
    client.click(PREFIX+"property.kind")
    client.click(PREFIX+"property.kind.chromatic")
    client.capture("timeline-properties")
    require(saved == digest(source), "The property editor committed before Apply")
    client.click(PREFIX+"apply")
    require(keys("transition")[0]["kind"] == "chromatic", "Effect change not committed")
    changed = scrub(client, .35)
    require(changed["transition"]["kind"] == "chromatic", "Preview ignored effect change")
    client.capture("timeline-chromatic")
    client.edit("history.undo")
    client.frames()
    require(saved == digest(source), "Undo did not restore the previous effect")
    proof["propertyChange"] = changed["transition"]
    for lane in ("camera", "pose", "expression", "audio", "transition"):
        old = digest(source)
        if lane == "transition":
            client.click(PREFIX+"transition.0")
            client.click(PREFIX+"remove")
            require(not keys(lane), "Transition removal failed")
        # Keep an earlier row selected. The inspector must never interpret a
        # camera offset as an expression, audio cue or incoming effect.
        if lane != "camera":
            client.click(PREFIX+"camera.1")
        prior = len(keys(lane))
        state = scrub(client, .35)
        print("Insert", lane, "at", state["seconds"], flush=True)
        client.click(PREFIX+lane+".add")
        client.frames()
        require(len(keys(lane)) == prior+1, ("Add key", lane, state["seconds"], keys(lane)))
        require(any(abs(entry.get("time", entry.get("start", 0)) - state["seconds"]) < .001 for entry in keys(lane)), lane)
        client.edit("history.undo")
        client.frames()
        if lane == "transition":
            client.edit("history.undo")
            client.frames()
        require(digest(source) == old, "Undo insertion failed on " + lane)
        proof["inserted"].append(lane)
    before = scrub(client, .79)
    require(before["poses"]["face"]["variant"] == 2 and before["camera"][0] > -8, before)
    image = picture(client, "timeline-after")
    with Image.open(client.out / "captures/timeline-after.png") as frame:
        proof["framebuffer"] = frame.size  # The OS can cap the requested client area.
    scrub(client, .12)
    scrub(client, .97)
    same = scrub(client, .79)
    back = picture(client, "timeline-rewind")
    delta = compare_viewports(image, back)
    proof.update(rewindDifference=delta, driftPixels=delta["pixels"], sample=before, documentSha256=digest(source))
    require(same == before and not delta["pixels"], ("Non-deterministic backward seek", delta))
    seek = client.edit("workbench.sequence")["current"]
    require(set(seek["audio"]) == {"signal-relay", "last-train"}, seek)
    scrub(client, .18)
    require(not client.edit("workbench.sequence")["current"]["audio"], "Early audio cue")
    require(client.workspace()["storyTimeline"]["audioStarts"] == 0, "Scrubbing triggered an audio source")
    client.click(PREFIX+"play")
    client.frames(44)
    playing = json.loads(client.query("render.layered2d"))
    require(playing["seconds"] > .18, "Timeline playback did not advance")
    proof["transport"] = client.workspace()["storyTimeline"]
    require(proof["transport"]["audioStarts"] == 2, proof["transport"])
    client.click(PREFIX+"rewind")
    require(not client.workspace()["storyTimeline"]["audition"], "Audition continued after rewind")
    require(json.loads(client.query("render.layered2d"))["seconds"] == 0, "Rewind failed")
    require(digest(source) == proof["documentSha256"], "Preview wrote to disk")
    return image


def open_telemetry(client):
    client.click("menu.View")
    client.click("layout.workbench")
    client.frames(12)


def run(executable, output, dpi, width=1744, height=1184):
    proof = dict(actions=[], captures={}, drags={}, inserted=[], passed=False, size=[width, height])
    args = SimpleNamespace(exe=executable, project=SAMPLE/"project.azureproject", output=output,
                           mode="layout", validation=False, english=False, profile=False,
                           dpi=dpi, width=round(width*dpi), height=round(height*dpi))
    prepare(args)
    home = output/"车站剧本"
    home.mkdir()
    args.project = home/args.project.name
    shutil.copy2(SAMPLE / args.project.name, args.project)
    for folder in ("assets", "config"):
        shutil.copytree(SAMPLE/folder, home/folder, ignore=shutil.ignore_patterns("*.azmeta", ".azure"))
    source = home/"assets/story.azluadata"
    deadline = time.monotonic() + 128
    try:
        with editor(args, proof, deadline) as client:
            image = exercise(client, proof, source)
            open_telemetry(client)
        require(read(output/"runtime.json")["audioStarts"] == 0, "Silent editing started audio")
        reopened = proof["reopened"] = dict(actions=[], captures={})
        args.output = output/"reopened"
        prepare(args)
        with editor(args, reopened, deadline) as client:
            select(client, "signal")
            state = scrub(client, .79)
            pixels = picture(client, "reopened")
            require(state == proof["sample"] and digest(source) == proof["documentSha256"], "Reopen changed the sample")
            delta = proof["reopenDifference"] = compare_viewports(image, pixels)
            open_telemetry(client)
        require(not delta["pixels"], ("Reopen changed pixels", delta))
        proof.update(passed=True)
        print("PASS", len(proof["drags"]), "drags", len(proof["inserted"]), "additions", proof["shutdown"])
    finally:
        write_json(output/"proof.json", proof)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--dpi", type=float, default=1.)
    parser.add_argument("--width", type=int, default=1744)
    parser.add_argument("--height", type=int, default=1184)
    args = parser.parse_args()
    run(args.executable.resolve(), args.output.resolve(), args.dpi, args.width, args.height)
