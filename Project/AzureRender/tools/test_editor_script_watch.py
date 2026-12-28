"""Drive script watches and gameplay controls on the installed editor's swapchain."""
import argparse
import ctypes
import json
import math
from pathlib import Path
import shutil
import uuid

from editor_test_host import EditorHost
from test_editor_publish_receipt import screenshot, seed_pipeline_cache
from test_story_source_reload import fingerprint, require


def value(snapshot, group, name):
    rows = [f for f in snapshot["fields"] if f["group"] == group and f["name"] == name]
    require(len(rows) == 1, (group, name, snapshot))
    return rows[0]


def read(host):
    current = host.edit("script.watch")
    require(current["playing"] and current["enabled"] and not current["truncated"] and not current["skipped"], current)
    return current


def capture(host, receipt, label):
    workspace = host.workspace()
    require(not workspace["uiErrors"] and workspace["panels"]["gameplay-debug"]["open"], workspace["uiErrors"])
    count = host.query("engine.screenshots")
    image = screenshot(host, receipt["id"] + "-" + label)
    require(host.query("engine.screenshots") == count + 1, label)
    shot = dict(image=image.name, **fingerprint(image), snapshot=read(host),
                panel=workspace["panels"]["gameplay-debug"]["rect"], view=workspace["image"])
    receipt["captures"][label] = shot
    return shot["snapshot"]


def play_in_viewport(host, receipt, name):
    state = json.loads(host.query("render.layered2d"))
    require(state["source"] == "runtime" and state["active"], state)
    width, height = json.loads(host.query("render.sampling"))["outputExtent"]
    if name == "vn-next":
        # The sample's Rml navigation bar begins 19dp from the left edge at DPI 1.
        x, y = 40, height - 18
    else:
        item = next(item for item in state["regions"] if item["id"] == name)
        left, top, w, h = item["bounds"]
        require(w > 10 and h > 10, item)
        x, y = left + w/2, top + h/2
    require(0 < x < width and 0 < y < height, (x, y, width, height))
    image = host.workspace()["image"]
    offset = [image["width"] * (x/width - .5), image["height"] * (y/height - .5)]
    event = dict(target="viewport.image", offset=offset)
    receipt["clicks"].append(dict(id=name, extent=[width, height], point=[x, y], **event))
    host.click(**event)


def pause_on(host, name, clues, lit):
    host.click("watch.pause")
    shot = read(host)
    require(shot["paused"] and value(shot, "story", "node")["value"] == name and
            value(shot, "variables", "clues")["value"] == clues and
            value(shot, "variables", "lit")["value"] is lit, shot)
    return shot


def exercise(host, receipt):
    idle = host.edit("script.watch")
    require(not idle["playing"] and not idle["pinned"] and not idle["fields"], idle)
    host.click("tool.gameplay-debug")
    host.click("play")
    widgets = host.workspace()["widgets"]
    if "watch.pause" not in widgets and "tab.gameplay-debug" in widgets:
        host.click("tab.gameplay-debug")
    first = pause_on(host, "pan", 0, False)
    require(not first["pinned"], first)
    host.click("watch.pin")
    initial = capture(host, receipt, "reference")
    require(initial["pinned"] and all(f["change"] == "equal" for f in initial["fields"]), initial)
    host.frames(10)
    require(read(host) == initial, "Paused variables changed")
    host.click("watch.step")
    stepped = capture(host, receipt, "step")
    forward = value(stepped, "story", "seconds")
    step = forward["value"] - forward["reference"]
    require(stepped["paused"] and forward["change"] == "changed" and
            math.isclose(step, 1/60, rel_tol=0, abs_tol=.000001), stepped)
    receipt["stepSeconds"] = step
    host.click("watch.resume")
    play_in_viewport(host, receipt, "inspect-beacon")
    pause_on(host, "quiet", 1, False)
    inspected = capture(host, receipt, "inspect")
    counter = value(inspected, "variables", "clues")
    require(counter["reference"] == 0 and counter["change"] == "changed" and
            value(inspected, "variables", "lit")["change"] == "equal", inspected)
    host.click("watch.changes")
    capture(host, receipt, "filtered")
    host.click("watch.changes")
    host.click("watch.resume")
    play_in_viewport(host, receipt, "vn-next")
    if value(read(host), "story", "node")["value"] == "quiet":
        play_in_viewport(host, receipt, "vn-next")
    require(value(read(host), "story", "node")["value"] == "pan", "Did not return to the station")
    play_in_viewport(host, receipt, "light-beacon")
    pause_on(host, "signal", 2, True)
    signalled = capture(host, receipt, "signal")
    require(value(signalled, "variables", "lit")["reference"] is False and
            value(signalled, "variables", "clues")["reference"] == 0 and
            value(signalled, "story", "node")["reference"] == "pan", signalled)
    host.click("watch.pin")
    rebased = capture(host, receipt, "repin")
    require(all(f["change"] == "equal" for f in rebased["fields"]), rebased)
    host.click("watch.clear")
    require(not read(host)["pinned"], "Clear did not release the reference")
    host.click("watch.pin")
    host.click("stop")
    final = host.edit("script.watch")
    require(final == idle, final)
    host.click("play")
    pause_on(host, "pan", 0, False)
    require(not read(host)["pinned"], "New runtime inherited a reference")
    host.click("stop")
    require(host.edit("script.watch") == idle, "Watch survived Stop")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    parser.add_argument("--startup-timeout", type=float, default=45)
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    install, output = args.install.resolve(strict=True), args.output.resolve()
    executable = install / "bin/AzureRender.exe"
    source = install / "share/AzureRender/examples/visual-novel"
    require(not output.is_relative_to(install) and not output.exists(), output)
    project = output / "脚本观察 试玩"
    shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure", "__pycache__"))
    seed_pipeline_cache(project, args.pipeline_cache)
    table = project / "assets/story.azluadata"
    receipt = dict(passed=False, physicalInput=False, id="watch-" + uuid.uuid4().hex[:8],
                   executable=fingerprint(executable), story=fingerprint(table), captures={}, clicks=[])
    try:
        with EditorHost(executable, project / "project.azureproject", output,
                        startup_timeout=args.startup_timeout) as host:
            exercise(host, receipt)
        require(fingerprint(table) == receipt["story"], "Watch rewrote the source table")
        receipt["passed"] = True
    finally:
        (output / "watch.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(dict(passed=True, clicks=len(receipt["clicks"]), frames=len(receipt["captures"]),
                          stepSeconds=receipt["stepSeconds"]), ensure_ascii=False))


if __name__ == "__main__":
    main()
