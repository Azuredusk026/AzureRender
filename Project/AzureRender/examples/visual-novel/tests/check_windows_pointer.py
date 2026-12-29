"""Windows-only, opt-in replay through the hidden GLFW window of a private Player."""
import argparse
import os
from pathlib import Path
import shutil

import numpy as np
from PIL import Image

from test_replay import SAMPLE, gpu_passes, read, sha, write
from window_input import capture_player, package_inputs, require


WIDTH, HEIGHT, FRAMES = 960, 540, 292
PHOTOS = dict(ready=37, held=59, quiet=103, again=181, active=205, lit=268)


def points(project, created):
    # Independent expected centers in the 640 x 360 sample after its 80 px pan.
    story = read(project.parent/"assets/story.azluadata")["value"]
    rows = {item["id"]: item for item in story["hotspots"]}

    def center(name, node):
        row = rows[name]
        require((row["source"], row["node"], row["layer"]) == ("pan", node, "beacon"), row)
        x, y, w, h = row["rect"]
        pt = round((x + w/2 - 80)*WIDTH/640), round((y + h/2)*HEIGHT/360)
        require(9 <= pt[0] < WIDTH-9 and 9 <= pt[1] < HEIGHT-9, pt)
        return pt

    first = center(created or "inspect-beacon", "quiet")
    second = center("light-beacon", "signal")
    if created:
        x, y, w, h = rows["inspect-beacon"]["rect"]
        require(not (x <= first[0]*640/WIDTH+80 < x+w and y <= first[1]*360/HEIGHT < y+h),
                "Expected a separate region drawn in the viewport")
    return first, second


def verify(work, program, project, packaged, events, story_hash):
    log = (work/"player.log").read_text(encoding="utf-8", errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and not any(key in log for key in (
        "[error]", "VUID-", "Validation Error", "[warning][script]")), log[-1200:])
    runtime, timing = read(work/"runtime.json"), read(work/"timing.json")
    require(timing["samples"] == FRAMES and len(list((work/"raw").glob("frame_*.png"))) == FRAMES, "Frames")
    require(runtime["activeScripts"] == 1 and runtime["audioStarts"] >= 2, "Story or audio missing")
    require(not runtime["scriptErrors"] and not runtime["presentationErrors"] and runtime["uiDrawCalls"] > 0,
            "Presentation failure")
    story = read(project.parent/"assets/story.azluadata")["value"]
    states = []
    for suffix, node, number, lit in (("", "quiet", 1, False), ("-auto", "signal", 2, True)):
        slot, = (work/"profile").glob("*/save-"+story["saveSlot"]+suffix+".json")
        data = read(slot)["payload"]
        require(data[3] == node and data[8] == "pan" and dict(data[7]) == dict(clues=number, lit=lit), data)
        states.append(dict(node=node, variables=dict(data[7]), fromNode=data[8], slotSha256=sha(slot)))
    photos = {}
    for name, index in PHOTOS.items():
        with Image.open(work/"raw"/f"frame_{index:06}.png") as image:
            require(image.size == (WIDTH, HEIGHT), image.size)
            photos[name] = np.asarray(image.convert("RGB"), dtype=np.int16)

    def delta(a, b, event):
        x, y = events[event]["client"]
        return float(np.abs(photos[a]-photos[b])[y-9:y+9, x-9:x+9].mean())

    require(story_hash == sha(project.parent/"assets/story.azluadata"), "Changed story")
    diff = [delta("held", "ready", 0), delta("active", "again", 6)]
    require(min(diff) > 3, diff)
    summary = dict(playerSha256=sha(program), storySha256=story_hash, device=timing["gpu"],
                   frames=FRAMES, packaged=packaged,
                   validationScript=False, window="GLFW / Win32", size=[WIDTH, HEIGHT], messages=events,
                   states=states, liveBuffers=0, liveImages=0, audioStarts=runtime["audioStarts"],
                   pressedDelta=diff, samples=PHOTOS, gpu=gpu_passes(work))
    write(work/"summary.json", summary)
    print(summary, flush=True)


def run(args):
    require(os.name == "nt" and os.getenv("AZURE_DISPATCH_SERIAL") == "1",
            "Run this optional Windows capture through dispatch.py")
    work = args.output.resolve()
    work.mkdir(parents=True)
    if args.package:
        require(not args.project and not args.created, "Use --executable for an editor-authored project")
        folder = args.package.resolve()
        program, project, resources = package_inputs(folder)
    else:
        resources = work
        program = args.executable.resolve()
        project = work/"project.azureproject"
        source = args.project.resolve() if args.project else SAMPLE/project.name
        shutil.copyfile(source, project)
        for asset in ("assets", "config"):
            shutil.copytree(source.parent/asset, work/asset, ignore=shutil.ignore_patterns("*.azmeta", ".azure"))
    targets = points(project, args.created)
    story_hash = sha(project.parent/"assets/story.azluadata")
    first, second = targets
    sequence = [(44, 62, first), (108, 119, (140, 522)), (133, 145, (43, 522)), (190, 208, second)]
    events = capture_player(program, project, resources, work, (WIDTH, HEIGHT), FRAMES, sequence,
                            packaged=bool(args.package))
    verify(work, program, project, bool(args.package), events, story_hash)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--executable", type=Path)
    source.add_argument("--package", type=Path)
    parser.add_argument("--project", type=Path, help="Use the project written by check_hotspots.py")
    parser.add_argument("--created", help="Click this newly drawn region before returning to the lamp")
    parser.add_argument("--output", type=Path, required=True)
    run(parser.parse_args())
