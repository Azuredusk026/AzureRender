"""Exercise source replacement, rejection and isolated playback with a real installed editor."""
import engine_paths  # Shared tool imports for direct runs and discovery.
import argparse
import ctypes
import hashlib
import json
import os
from pathlib import Path
import shutil
import time
import uuid

from PIL import Image, ImageChops

from graph_input import GraphHost, open_panel, show_story_and_scene
from test_editor_publish_receipt import screenshot, seed_pipeline_cache


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def encode(data):
    return (json.dumps(data, ensure_ascii=False, separators=(",", ":")) + "\n").encode()


def fingerprint(file):
    return {"sha256": hashlib.sha256(file.read_bytes()).hexdigest(), "mtime": file.stat().st_mtime_ns}


def replace(file, data):
    """Model an atomic save with the original modification time."""
    stamp = file.stat()
    staged = file.with_name(uuid.uuid4().hex + ".tmp")
    staged.write_bytes(data)
    os.utime(staged, ns=(stamp.st_atime_ns, stamp.st_mtime_ns))
    os.replace(staged, file)
    require(file.stat().st_mtime_ns == stamp.st_mtime_ns and file.read_bytes() == data, file)


def changed_pixels(a, b):
    require(a.size == b.size, (a.size, b.size))
    channels = ImageChops.difference(a, b).split()
    maximum = ImageChops.lighter(ImageChops.lighter(*channels[:2]), channels[2])
    return sum(maximum.histogram()[9:])


def sample(host):
    state = json.loads(host.query("render.layered2d"))
    state.pop("frame")
    require(state["active"] and state["source"] in ("preview", "runtime"), state)
    return state


def capture(host, receipt, label):
    workspace = host.workspace()
    require(not workspace["uiErrors"], workspace["uiErrors"])
    rect = workspace["image"]
    x, y, w, h = (round(rect[k]) for k in ("x", "y", "width", "height"))
    count = host.query("engine.screenshots")
    path = screenshot(host, receipt["id"] + "-" + label)
    require(host.query("engine.screenshots") == count + 1, "Missing " + label)
    with Image.open(path) as frame:
        receipt.setdefault("size", list(frame.size))
        require(receipt["size"] == list(frame.size), frame.size)
        # Skip the live renderer's timing overlay and the viewport borders.
        bounds = x + 8, y + 52, x + w - 8, y + h - 8
        require(0 <= bounds[0] < bounds[2] <= frame.width and
                0 <= bounds[1] < bounds[3] <= frame.height, (rect, frame.size))
        view = frame.crop(bounds).convert("RGB")
    require(any(lo != hi for lo, hi in view.getextrema()), label)
    receipt["captures"][label] = dict(image=path.name, bounds=bounds, **fingerprint(path),
                                      sample=sample(host), source=host.edit("story.source.status"))
    return view


def click(host, widget):
    ws = host.workspace()
    x, y, w, h = ws["widgets"][widget]
    if widget.startswith("story."):
        left, top, width, height = ws["panels"]["story-writing"]["rect"]
        require(left < x + w / 2 < left + width and top + 20 < y + h / 2 < top + height, (widget, ws["widgets"][widget]))
    host.click(widget)


def wait_source(host, check, timeout=7):
    # Hot reload can invalidate the version between two IPC messages. The
    # workspace returns the active document and its status in one observation.
    until = time.monotonic() + timeout
    expected = None
    while True:
        snapshot = host.workspace()
        document = snapshot["document"]["documentId"]
        if expected is None:
            expected = document
        require(document == expected, ("Document changed while watching source", expected, document))
        status = snapshot["storySource"]
        if check(status):
            host.frames()
            return status
        require(time.monotonic() < until, status)
        host.frames(8)


def exercise(host, table, layers, receipt):
    document = host.edit("story.describe")
    require(Path(document["path"]).samefile(table), document["path"])
    node = next(n for n in document["document"]["nodes"] if n.get("timeline", {}).get("camera"))
    key = next(row for row in node["timeline"]["camera"] if 0 < row["offset"][0] < 10)
    second, ident = key["time"], node["id"]
    open_panel(host, "story-writing", "story.overflow")
    show_story_and_scene(host)
    host.edit("workbench.sequence.seek", node=ident, seconds=second,
              origin=document["document"]["start"], originTime=.5, mesh=True, particles=True)
    host.frames()
    position = host.edit("workbench.sequence")
    baseline = sample(host)
    require(baseline["source"] == "preview" and baseline["camera"] == key["offset"], baseline)
    original = capture(host, receipt, "original")
    start = host.edit("story.source.status")
    require(not start["watching"] and start["bound"] and not start["diagnostic"], start)
    click(host, "story.overflow")
    click(host, "story.source.watch")
    require(host.edit("story.source.status")["watching"], "Watch control")

    # One same-length camera key edit. The original time stamp is also retained.
    original_table, original_layers = table.read_bytes(), layers.read_bytes()
    wrapper = json.loads(original_table)
    target = next(n for n in wrapper["value"]["nodes"] if n["id"] == ident)
    authored = next(v for v in target["timeline"]["camera"] if v["time"] == second)
    authored["offset"][0] = 1 if key["offset"][0] != 1 else 8
    edited = encode(wrapper)
    require(len(edited) == len(original_table) and edited != original_table, "Story byte fixture")
    begin = time.monotonic()
    replace(table, edited)
    refreshed = wait_source(host, lambda s: s["generation"] > start["generation"])
    receipt["observedMs"] = {"story": round((time.monotonic() - begin) * 1000, 2)}
    camera = sample(host)
    require(camera["camera"] == authored["offset"] and camera["seconds"] == baseline["seconds"], camera)
    require(host.edit("workbench.sequence") == position, "Lost the incoming branch")
    shifted = capture(host, receipt, "camera")
    changed = receipt["changes"]
    changed["camera"] = changed_pixels(original, shifted)
    require(changed["camera"] > 1000, changed)

    # Material values change without allocating a different texture layout.
    scene = json.loads(original_layers)
    scene["ambient"] = [.05, .08, .12]
    scene["items"][0]["emission"] = .04
    darker = encode(scene)
    require(len(darker) == len(original_layers), "Scene byte fixture")
    begin = time.monotonic()
    replace(layers, darker)
    accepted = wait_source(host, lambda s: s["bindingReuses"] > refreshed["bindingReuses"])
    receipt["observedMs"]["scene"] = round((time.monotonic() - begin) * 1000, 2)
    require(not accepted["diagnostic"] and accepted["reloads"] == start["reloads"] + 2, accepted)
    require(host.edit("workbench.sequence") == position and sample(host) == camera, "Scene update displaced time")
    dark = capture(host, receipt, "lighting")
    changed["lighting"] = changed_pixels(shifted, dark)
    require(changed["lighting"] > 1000, changed)

    # Incomplete data and incompatible texture bindings retain the last good frame.
    replace(table, b"{")
    invalid = wait_source(host, lambda s: bool(s["diagnostic"]))
    require(invalid["generation"] == accepted["generation"], invalid)
    changed["partial"] = changed_pixels(dark, capture(host, receipt, "partial"))
    require(changed["partial"] == 0 and sample(host) == camera, changed)
    replace(table, edited)
    wait_source(host, lambda s: not s["diagnostic"])
    scene["items"][0]["image"] = scene["items"][1]["image"]
    replace(layers, encode(scene))
    incompatible = wait_source(host, lambda s: "resource bindings" in s["diagnostic"])
    require(incompatible["generation"] == accepted["generation"], incompatible)
    changed["layout"] = changed_pixels(dark, capture(host, receipt, "layout"))
    require(changed["layout"] == 0 and sample(host) == camera, changed)
    replace(layers, darker)
    wait_source(host, lambda s: not s["diagnostic"])

    click(host, "story.overflow")
    click(host, "story.source.watch")
    disabled = host.edit("story.source.status")
    require(not disabled["watching"], disabled)
    # Project also watches directory timestamps. Cross one complete index
    # rebuild to prove that it cannot override a disabled source watcher.
    previous = host.workspace()["contentNavigation"]["statistics"]["catalogBuilds"]
    replace(layers, original_layers)
    host.frames(10)
    until = time.monotonic() + 10
    while True:
        stats = host.workspace()["contentNavigation"]["statistics"]
        if stats["catalogBuilds"] > previous and not stats["refreshing"]:
            break
        require(time.monotonic() < until, stats)
        host.frames(5)
    current = host.edit("story.source.status")
    require(current["checks"] == disabled["checks"] and current["generation"] == disabled["generation"],
            "Watch remained active")
    changed["watchOff"] = changed_pixels(dark, capture(host, receipt, "watch-off"))
    require(changed["watchOff"] == 0, changed)
    click(host, "story.overflow")
    click(host, "story.source.reload")
    require(host.edit("workbench.sequence") == position and sample(host) == camera, "Manual reload")
    changed["manualRestore"] = changed_pixels(shifted, capture(host, receipt, "manual"))
    require(changed["manualRestore"] == 0, changed)

    # The production director freezes the runtime at the editor's current time.
    before = fingerprint(table)
    click(host, "story.play-options")
    click(host, "story.play-current")
    host.frames(12)
    running = sample(host)
    require(running["source"] == "runtime" and running["camera"] == camera["camera"] and
            abs(running["seconds"] - second) < 1.e-5, running)
    watch = host.edit("script.watch")
    playhead = {field["name"]: field["value"] for field in watch["fields"] if field["group"] == "story"}
    require(watch["enabled"] and not watch["pinned"] and not watch["truncated"] and
            playhead["node"] == ident and playhead["frozen"] is True and
            abs(playhead["seconds"] - second) < 1.e-5, watch)
    capture(host, receipt, "play")
    require(fingerprint(table) == before, "Preview wrote to the authored story")
    click(host, "stop")
    host.frames(8)
    require(fingerprint(table) == before and sample(host) == camera, "Stop affected the asset or cursor")
    require(not host.edit("script.watch")["fields"], "A frozen playhead survived Stop")
    receipt.update(playback={"table": before, "sample": running, "watch": playhead}, cursor=position,
                   final=host.edit("story.source.status"))
    capture(host, receipt, "stop")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--install", type=Path, required=True)
    parser.add_argument("--source", type=Path, help="Standalone visual-novel example for a template-only install")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--pipeline-cache", type=Path)
    parser.add_argument("--startup-timeout", type=float, default=45)
    args = parser.parse_args()
    ctypes.WinDLL("user32").SetProcessDPIAware()
    install, output = args.install.resolve(strict=True), args.output.resolve()
    executable = install / "bin/AzureRender.exe"
    source = (args.source or install / "share/AzureRender/examples/visual-novel").resolve(strict=True)
    require(not output.is_relative_to(install) and not output.is_relative_to(source) and not output.exists(), output)
    project = output / "热更新 测试"
    shutil.copytree(source, project, ignore=shutil.ignore_patterns(".azure", "__pycache__"))
    seed_pipeline_cache(project, args.pipeline_cache)
    table, layers = project / "assets/story.azluadata", project / "assets/platform.azure2d"
    for asset in (table, layers):
        require(asset.is_file() and asset.resolve().is_relative_to(project.resolve()), asset)
        asset.write_bytes(encode(json.loads(asset.read_bytes())))
    receipt = dict(passed=False, id="reload-" + uuid.uuid4().hex[:8], captures={}, changes={},
                   original={"story": fingerprint(table), "scene": fingerprint(layers)},
                   executable=fingerprint(executable), physicalInput=False)
    try:
        with GraphHost(executable, project / "project.azureproject", output,
                        startup_timeout=args.startup_timeout) as host:
            exercise(host, table, layers, receipt)
        receipt["passed"] = True
    finally:
        (output / "reload.json").write_text(json.dumps(receipt, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps(dict(passed=True, changes=receipt["changes"], summary=str(output / "reload.json")),
                     ensure_ascii=False))


if __name__ == "__main__":
    main()
