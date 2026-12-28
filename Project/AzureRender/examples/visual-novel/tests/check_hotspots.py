"""Draw, move and resize Story hotspots using viewport input in the production editor."""
import argparse
import json
from pathlib import Path
import shutil
import sys
import time
from types import SimpleNamespace

from PIL import Image

SAMPLE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(SAMPLE.parents[1]/"tools"))
from workbench_host import digest, editor, prepare, read, require, write_json
from check_timeline import open_telemetry

PREFIX = "story.hotspot."
VIEWPORT = "viewport.image"


def regions(path):
    return {item["id"]:item for item in read(path)["value"]["hotspots"]}


def select(client):
    client.click("tab.story-writing")
    client.click("story.mode.explore")
    client.click("story.node")
    client.click("story.node.pan")
    client.frames()
    client.capture("hotspots-overview")
    ws = client.workspace()["widgets"]
    require(PREFIX+"box.inspect-beacon" in ws, "Missing exploration overlay")
    width = ws[PREFIX+"time"][2]
    client.click(PREFIX+"time", offset=[int(width/2)-2,0])
    client.frames()
    frame = json.loads(client.query("render.layered2d"))
    require(frame["camera"] == [80,0] and frame["source"] == "preview", frame)


def handles(client, label):
    ws = client.workspace()["widgets"]
    observed = []
    with Image.open(client.out / "captures" / (label + ".png")) as frame:
        image = frame.convert("RGB")
        for i in range(4):
            x, y = map(round, center(ws[PREFIX+"corner."+str(i)]))
            # Filled centers are part of the real viewport overlay. Check the
            # framebuffer as well as the hit-test rectangle exposed by ImGui.
            rgb = image.getpixel((x, y))
            require(max(abs(a-b) for a,b in zip(rgb, (255,197,111))) <= 2, (label, i, x, y, rgb))
            observed.append([x, y])
    return observed


def drag(client, source, proof, start, stop, label, cancel=False):
    x,y,w,h = client.workspace()["widgets"][VIEWPORT]
    before = digest(source)
    def mouse(point, held):
        client.input("mouse", target=VIEWPORT, down=held,
                     offset=[round(point[0]-x-w/2),round(point[1]-y-h/2)])
    mouse(start, True)
    mouse(((start[0]+stop[0])/2, (start[1]+stop[1])/2), True)
    mouse(stop, True)
    require(digest(source) == before, "Pointer movement published an intermediate document")
    if cancel:
        client.input("key", key="Escape", down=True)
        client.input("key", key="Escape", down=False)
    else:
        client.call("screenshot", label=label+"-held")
        client.frames()
        path = client.out/"captures"/(label+"-held.png")
        proof["captures"][label+"-held"] = dict(sha256=digest(path))
        held = handles(client, label+"-held")
    mouse(stop, False)
    client.frames()
    if cancel:
        require(digest(source) == before, "Cancelled gesture wrote a file")
        proof["cancelled"] = True
        return
    after = digest(source)
    require(before != after, f"No document edit on {label}")
    result = regions(source)["area-1"]
    client.capture(label)
    final = handles(client, label)
    require(held == final, (label, "Handles moved on release", held, final))
    client.edit("history.undo")
    client.frames()
    require(digest(source) == before, f"One undo did not restore the original bytes after {label}")
    client.edit("history.redo")
    client.frames()
    require(digest(source) == after, f"Redo did not restore the changed bytes after {label}")
    proof["gestures"][label] = dict(before=before, after=after, rect=result["rect"], undoRedo=True,
                                    start=start, stop=stop, deferredWrite=True, handleCenters=final)
    return result


def center(box):
    return (box[0]+box[2]/2, box[1]+box[3]/2)


def gesture_tests(client, source, proof):
    select(client)
    client.capture("hotspots-pan")
    with Image.open(client.out / "captures/hotspots-pan.png") as frame:
        proof["framebuffer"] = frame.size
    ws = client.workspace()["widgets"]
    x,y,w,h = ws[VIEWPORT]
    scale = max(w/640,h/360)
    def point(cx,cy):
        return x+w/2+scale*(cx-320-80), y+h/2+scale*(cy-180)
    def box():
        return client.workspace()["widgets"][PREFIX+"box.area-1"]
    def check(event, expected):
        require(event["source"] == "pan" and event["layer"] == "beacon", event)
        require(event["when"] == {"clues":{"op":"<","value":1}} and event["node"] == "quiet", event)
        require(max(abs(a-b) for a,b in zip(event["rect"], expected)) < 2, (event,expected))
        actual = box()
        l,t,r,b = event["rect"]
        projected = [*point(l,t), r*scale,b*scale]
        require(max(abs(a-b) for a,b in zip(actual,projected)) < 2.2, (actual,projected))

    initial = regions(source)
    original = digest(source)
    # Two conditions share a lamp. Each destination must be selectable
    # directly on the canvas without changing the geometry or the source.
    tags = {k:ws[PREFIX+"tag."+k] for k in initial}
    a,b = tags.values()
    require(a[1]+a[3] <= b[1] or b[1]+b[3] <= a[1], ("Overlapping labels", tags))
    for region, lit in (("light-beacon", True), ("inspect-beacon", False)):
        client.click(PREFIX+"tag."+region)
        client.frames()
        controls = client.workspace()["widgets"]
        require((PREFIX+"set.lit.op" in controls) == lit, ("Wrong branch", region))
        require(all(controls[PREFIX+"tag."+key] == rect for key,rect in tags.items()), "Branch label moved")
        if lit:
            client.capture("hotspots-layered")
    require(digest(source) == original, "Selecting a branch wrote the document")
    proof["branchLabels"] = tags
    # A new independent region remains in canvas space during the pan.
    client.click(PREFIX+"add")
    blank = drag(client, source, proof, point(250,110), point(330,200), "hotspots-new")
    require(blank["source"] == "pan" and "layer" not in blank and blank["label"] == "Inspect", blank)
    require(max(abs(a-b) for a,b in zip(blank["rect"], [170,110,80,90])) < 2, blank)
    client.edit("history.undo")
    client.frames()
    require(original == digest(source), "New region could not be undone")
    client.click(PREFIX+"selector")
    client.click(PREFIX+"choose.inspect-beacon")
    client.click(PREFIX+"copy")
    a,b = point(215,86), point(319,165)
    drag(client, source, proof, b, a, "cancelled", True)
    client.click(PREFIX+"copy")
    event = drag(client, source, proof, b, a, "hotspots-created")
    check(event, [215,86,104,79])
    start = center(box())
    event = drag(client, source, proof, start, (start[0]+41*scale, start[1]+18*scale), "hotspots-moved")
    check(event, [256,104,104,79])
    corner = center(client.workspace()["widgets"][PREFIX+"corner.3"])
    event = drag(client, source, proof, corner, (corner[0]+18*scale, corner[1]+23*scale), "hotspots-resized")
    check(event, [256,104,122,102])
    proof["corners"] = [3]
    for i in (0,1,2):
        saved = digest(source)
        corner = center(client.workspace()["widgets"][PREFIX+"corner."+str(i)])
        motion = (-11 if i % 2 == 0 else 11, -9 if i < 2 else 9)
        target = (corner[0]+scale*motion[0],corner[1]+scale*motion[1])
        changed = drag(client,source,proof,corner,target,"hotspots-corner-"+str(i))
        check(changed,[245 if i % 2 == 0 else 256, 95 if i < 2 else 104, 133,111])
        client.edit("history.undo")
        client.frames()
        require(digest(source) == saved, ("Undo corner",i))
        proof["corners"].append(i)
    final = regions(source)
    require(len(final) == 3 and all(final[k] == row for k,row in initial.items()), final)
    final_digest = digest(source)
    for name, op in (("when", "ge"), ("set", "subtract")):
        widget = PREFIX+name+".clues.op"
        client.click(widget)
        client.click(widget+"."+op)
    require(final_digest == digest(source), "Draft predicate leaked before apply")
    client.capture("hotspots-conditions")
    client.click(PREFIX+"apply")
    client.frames()
    updated = regions(source)["area-1"]
    require(updated["when"]["clues"] == {"op":">=","value":1} and
            updated["set"]["clues"] == {"op":"-=","value":1}, updated)
    proof["editedConditions"] = updated
    client.edit("history.undo")
    client.frames()
    require(final_digest == digest(source), "Undo did not restore predicate")
    client.click(PREFIX+"remove")
    require(regions(source) == initial, "Delete removed the wrong hotspot")
    client.edit("history.undo")
    client.frames()
    require(digest(source) == final_digest, "Undo delete changed the file")
    proof.update(deletedAndRestored=True, documentSha256=final_digest, final=event)


def run(executable, output, dpi):
    proof = dict(actions=[], captures={}, gestures={}, passed=False)
    args = SimpleNamespace(exe=executable, project=SAMPLE/"project.azureproject", output=output, mode="layout",
                           validation=False, english=False, profile=False, dpi=dpi, width=round(1744*dpi),
                           height=round(1184*dpi))
    prepare(args)
    home = output/"场景调查"
    home.mkdir()
    args.project = home/args.project.name
    shutil.copy2(SAMPLE/args.project.name, args.project)
    for folder in ("assets","config"):
        shutil.copytree(SAMPLE/folder, home/folder, ignore=shutil.ignore_patterns("*.azmeta",".azure"))
    source = home/"assets/story.azluadata"
    deadline = time.monotonic()+128
    try:
        with editor(args, proof, deadline) as client:
            gesture_tests(client,source,proof)
            open_telemetry(client)
        reopen = proof["reopened"] = dict(actions=[],captures={})
        args.output = output/"reopened"
        prepare(args)
        with editor(args, reopen, deadline) as client:
            select(client)
            client.click(PREFIX+"selector")
            client.click(PREFIX+"choose.area-1")
            client.capture("hotspots-reopened")
            require(len(handles(client, "hotspots-reopened")) == 4, "Missing handles on reopen")
            require(digest(source) == proof["documentSha256"] and regions(source)["area-1"] == proof["final"],
                    "Reopened document differs")
            require(PREFIX+"box.area-1" in client.workspace()["widgets"], "New hotspot disappeared")
            open_telemetry(client)
        proof.update(passed=True)
        print("PASS", len(proof["gestures"]), "gestures", proof["final"])
    finally:
        write_json(output/"proof.json", proof)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--dpi", type=float, default=1.)
    a = parser.parse_args()
    run(a.executable.resolve(), a.output.resolve(), a.dpi)
