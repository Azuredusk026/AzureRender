"""Replay the material graph, world-space volume and camera preview in AzureRender."""
import argparse
import json
from pathlib import Path
import time

from PIL import Image, ImageChops, ImageStat

from window_host import (activate, capture, crop, diff, drag, engine_paths, fixture, graph_menu,
                         inspect, launch, prepare, show, wait)


def settled(host, deadline=20):
    def check():
        doc = host.edit("mg.describe")
        if doc["pending"]:
            assert not doc["error"], doc["error"]
            return None
        for row in host.edit("developer.describe")["thumbnails"]:
            if row["asset"] == doc["asset"]:
                assert not row["error"], row
                if row["view"]["renderCount"] > 1:
                    return doc
        return None
    result = wait(host, check, deadline)
    host.frames(12)
    return result


def graph_test(host, project, off):
    def scene_pixels(label):
        x, y, w, h = show(host, "viewport.image")
        area = [x+w/2-105, y+h/2-105, 210, 210]
        result = crop(capture(host, label+"-viewport"), area)
        show(host, "mg.sphere")
        return result

    activate(host)
    graph_menu(host, "mg.new")
    host.click("mg.assign")
    host.edit("document.save")
    first = settled(host)
    assert first["graph"]["links"] == [{"from": 1, "to": 2, "pin": "baseColor"}]
    assert host.edit("material.slots", node="sample")["slots"][0]["override"] == first["asset"]
    # An unbound selection may be assigned next, but the binding pill must
    # still point to the model actually using this material.
    host.edit("node.select", id="side")
    host.frames()
    controls = host.workspace()["widgets"]
    bar, save = controls["mg.binding"], controls["mg.binding.save"]
    chip = bar[0] + .75 * (save[0] - bar[0] - save[2])
    host.click("mg.binding", offset=[chip - bar[0] - bar[2]/2, 0])
    assert host.workspace()["selection"] == ["sample"]
    widgets = host.workspace()["widgets"]
    original = capture(host, "original")
    before_scene = scene_pixels("original")
    sphere = widgets["mg.sphere"]
    assert sphere[2] >= 80 and sphere[3] >= 80
    host.click("mg.node.1")
    rows = host.workspace()["widgets"]
    color = rows["mg.field.color"]
    title = rows["mg.field.color.label"]
    assert title[0]+title[2] <= color[0] and title[1] < color[1]+color[3], (title, color)
    source = project.parent / "assets" / "Graph.azmatgraph"
    saved = source.read_bytes()

    def hold_color():
        # Keep the pointer down past the automatic bake delay. An intermediate
        # publication here would split this gesture into two undo records.
        deadline = time.monotonic()+.25
        while time.monotonic() < deadline:
            host.frames(4)
        host.frames(5)
        state = host.workspace()["materialGraph"]
        assert state["pending"] and state["revision"] > first["revision"], state
        assert source.read_bytes() == saved

    drag(host, "mg.field.color", "mg.field.color", delta=(-58, 0), offset=(-color[2]/2+14, 0), hold=hold_color)
    changed = host.edit("mg.describe")["graph"]
    assert changed != first["graph"], changed
    graph_menu(host, "mg.undo")
    assert host.edit("mg.describe")["graph"] == first["graph"]
    graph_menu(host, "mg.redo")
    assert host.edit("mg.describe")["graph"] == changed
    settled(host)
    start = time.monotonic()
    host.edit("mg.patch", node=1, fields=dict(color=[.025, .07, .99]))
    blue = settled(host)
    changed_screen = capture(host, "blue")
    elapsed = time.monotonic()-start
    view_pixels = diff(before_scene, scene_pixels("blue"))
    ball_pixels = diff(crop(original, sphere), crop(changed_screen, sphere))
    assert min(view_pixels, ball_pixels) > 100, (view_pixels, ball_pixels)
    host.click("mg.wire.0")
    graph_menu(host, "mg.disconnect")
    assert host.edit("mg.describe")["graph"]["links"] == []
    graph_menu(host, "mg.undo")
    assert host.edit("mg.describe")["graph"] == blue["graph"]
    graph_menu(host, "mg.redo")
    assert host.edit("mg.describe")["graph"]["links"] == []
    drag(host, "mg.canvas", "mg.out.1", "mg.in.2.baseColor")
    assert host.edit("mg.describe")["graph"] == blue["graph"]
    graph_menu(host, "mg.undo")
    assert not host.edit("mg.describe")["graph"]["links"]
    graph_menu(host, "mg.redo")
    assert host.edit("mg.describe")["graph"] == blue["graph"]
    host.click("mg.overflow")
    assert {"mg.add", "mg.browse", "mg.folder", "mg.expand", "mg.undo", "mg.redo"} <= host.workspace()["widgets"].keys()
    capture(host, "shader-menu")
    host.click("mg.add")
    host.click("mg.add.Math")
    before = settled(host)
    assert before["graph"]["nodes"][-1]["kind"] == "Math"
    screen = capture(host, "before-error")
    before_error = scene_pixels("before-error")
    material = project.parent/"assets/Graph.azurematerial"
    conserved = material.read_bytes()
    for sender, code in ((3, "Cycle"), (1, "TypeMismatch")):
        host.edit("mg.connect", passed=False, **{"from": sender, "to": 3, "pin": "a"})
        assert host.edit("diagnostic.query", source="material-graph", code=code)["entries"]
    host.frames(18)
    rejected = capture(host, "after-error")
    drift = diff(before_error, scene_pixels("after-error"))
    assert material.read_bytes() == conserved and host.edit("mg.describe")["graph"] == before["graph"]
    assert drift < 20 and diff(crop(screen, sphere), crop(rejected, sphere)) < 20, drift
    host.click("mg.node.2")
    host.click("mg.output")
    host.click("mg.binding.save")
    final = settled(host)
    assert final["graph"]["nodes"][1]["kind"] == "StylizedToon"
    assert json.loads(material.read_text(encoding="utf-8"))["typeId"] == "azure.profile"
    capture(host, "toon")
    for file, active in ((off, False), (project, True)):
        host.edit("project.open", path=str(file))
        host.frames(16)
        inspect(host, active)
    restored = host.edit("mg.open", asset=first["asset"])
    assert restored["graph"] == final["graph"]
    return dict(viewport=view_pixels, sphere=ball_pixels, reloadSeconds=elapsed, rejectedPixelDrift=drift,
                diagnostics=["Cycle", "TypeMismatch"], restored=True, remount=True)


def views_test(host, project, off):
    def control(key):
        if key in {"mg.undo", "mg.redo", "mg.save-scene"}:
            graph_menu(host, key)
        else:
            show(host, key)
            host.click(key)
        show(host, "viewport.image")

    activate(host, True)
    control("mg.cameras")
    show(host, "mg.camera.stack")
    assert "mg.empty" not in host.workspace()["widgets"]
    capture(host, "cameras")
    show(host, "viewport.image")
    host.edit("node.select", id="volume")
    host.frames(12)
    original = capture(host, "box")
    image_rect = host.workspace()["widgets"]["viewport.image"]
    host.edit("viewport.overlay-policy", category="post-process-volume", policy="hidden")
    host.frames(8)
    hidden = capture(host, "hidden")
    lines = diff(crop(original, image_rect, 75), crop(hidden, image_rect, 75))
    assert lines > 100 and "mg.volume.xp" not in host.workspace()["widgets"]
    host.edit("viewport.overlay-policy", category="post-process-volume", policy="selected")
    host.frames(8)
    def position():
        return host.workspace()["widgets"]["mg.volume.xp"][0]
    x = position()
    drag(host, "viewport.image", "mg.volume.xp", delta=(44, 0))
    moved = position()
    assert moved > x+25, (x, moved)
    control("mg.undo")
    assert abs(position()-x) < 2
    control("mg.redo")
    assert abs(position()-moved) < 2
    drag(host, "viewport.image", "mg.volume.falloff.xp", delta=(34, 0))
    control("mg.save-scene")
    capture(host, "resized")
    level = json.loads((project.parent/"assets/test.azurelevel").read_text(encoding="utf-8"))
    volume = next(n for n in level["nodes"] if n["id"] == "volume")["components"]["azure.post-process"]["data"]
    assert volume["halfExtents"][0] > 1.2 and volume["blendDistance"] > .55, volume
    host.edit("document.reload")
    host.edit("node.select", id="volume")
    show(host, "viewport.image")
    host.frames(8)
    assert abs(position()-moved) < 2
    host.edit("mg.volume", node="volume", blendDistance=0)
    host.frames(6)
    def falloff_offset():
        return host.workspace()["widgets"]["mg.volume.falloff.xp"][0]-position()
    assert 16 < falloff_offset() < 25
    drag(host, "viewport.image", "mg.volume.falloff.xp", delta=(35, 0))
    assert falloff_offset() > 28
    control("mg.undo")
    assert 16 < falloff_offset() < 25
    control("mg.undo")
    assert falloff_offset() > 60
    host.edit("node.select", id="sample")
    host.frames(5)
    cameras = host.edit("mg.cameras")["order"]
    assert [c["type"] for c in cameras] == ["TargetTexture", "Base", "Overlay"], cameras
    def view(mode):
        control("mg.camera."+mode)
        state = wait(host, lambda: (lambda m: m if m["ready"] else None)(host.edit("mg.cameras")))
        assert (mode == "stack" and state["mode"] == "stack") or state["camera"] == mode, state
        handles = state["views"]
        assert all(host.edit("preview.inspect", handle=v)["renderer"] == "character" for v in handles.values())
        start = {k: host.edit("preview.inspect", handle=v)["renderCount"] for k, v in handles.items()}
        host.frames(10)
        assert all(host.edit("preview.inspect", handle=v)["renderCount"] > start[k] for k, v in handles.items())
        r = host.workspace()["widgets"]["mg.camera.image"]
        return crop(capture(host, "camera-"+mode), r, 6)
    base, overlay, target, stack = (view(k) for k in ("base", "layer", "target", "stack"))
    changes = [diff(base, overlay), diff(base, target), diff(base, stack), diff(overlay, stack)]
    assert min(changes) > 100, changes
    # The GPU may blend in linear space before presentation. Use a tolerance
    # on mean channel error, and check the two endpoints independently.
    mixed = Image.blend(base, overlay, .5)
    blend_error = max(ImageStat.Stat(ImageChops.difference(stack, mixed)).mean)
    assert blend_error < 1.5, blend_error
    for opacity, expected in ((0, base), (1, overlay)):
        host.edit("mg.camera", mode="stack", opacity=opacity)
        host.frames(6)
        rect = host.workspace()["widgets"]["mg.camera.image"]
        shot = crop(capture(host, "opacity-"+str(opacity)), rect, 6)
        assert diff(shot, expected) < 25
    control("mg.camera.off")
    assert not host.edit("mg.cameras")["views"]
    assert not host.edit("developer.describe")["views"]
    assert "mg.camera.image" not in inspect(host, True, True)["widgets"]
    # Switch projects with a live Vulkan preview still in flight.
    control("mg.camera.base")
    wait(host, lambda: host.edit("mg.cameras")["ready"])
    host.edit("project.open", path=str(off))
    host.frames(14)
    inspect(host, False)
    assert not host.edit("developer.describe")["views"]
    return dict(visibleBounds=lines, dragPixels=moved-x, halfExtents=volume["halfExtents"],
                blend=volume["blendDistance"], order=[v["camera"] for v in cameras], differences=changes,
                stackBlendError=blend_error, opacityEndpoints=True, zeroFalloff=True, liveUnmount=True)


def run(exe, output, part):
    output.mkdir(parents=True, exist_ok=False)
    project = fixture(output/"on", True, part == "views")
    off = fixture(output/"off", False)
    profile = prepare(project, exe.parent/"shader-reload.json") if part == "shader" else None
    with launch(exe, off if part == "bare" else project, output, profile) as host:
        if part == "bare":
            before = inspect(host, False)
            assert "material-graph" not in {p["id"] for p in host.edit("package.list")["packages"]}
            host.edit("project.open", path=str(project))
            host.frames(14)
            state = inspect(host, False)
            # The shell localizes its project error. Verify the missing package,
            # the failed open and the retained document independently.
            assert state["document"] == before["document"] and Path(state["project"]["path"]) == off
            assert any(f["source"] == "project.open" and f["severity"] == "error" and f not in before["feedback"]
                       for f in state["feedback"]), state["feedback"]
            result = dict(empty=True, unavailable=True)
        elif part == "views":
            result = views_test(host, project, off)
        elif part == "shader":
            from window_shader import shader_test
            result = shader_test(host, project, profile, settled)
        else:
            result = graph_test(host, project, off)
    if profile:
        from window_shader import reopen_test
        result["restart"] = reopen_test(exe, project, profile, output/"reopened", settled)
    (output/"result.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--part", choices=("graph", "views", "shader", "bare"), default="graph")
    parser.add_argument("--executable", type=Path)
    args = parser.parse_args()
    exe = args.executable or engine_paths.BUILD / ("AzureEditorBare.exe" if args.part == "bare" else "AzureRender.exe")
    run(exe.resolve(strict=True), args.output.resolve(), args.part)
