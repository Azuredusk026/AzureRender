"""Exercise the shader service, including real time in both rendered views."""
import json
import subprocess
import time

from window_host import activate, capture, crop, diff, graph_menu, launch, show, wait
from prepare_reload import BASELINE


def reopen_test(exe, project, profile, output, settled):
    config = json.loads(profile.read_text(encoding="utf-8"))
    inputs = profile.parent/config["sourceRoot"]/"graph_inputs.glsl"
    assert inputs.read_bytes() == BASELINE.encode()
    with launch(exe, project, output, profile) as host:
        activate(host)
        assert not host.edit("mg.describe")["asset"]
        def restored():
            state = host.edit("developer.describe")
            assert state["shaderState"] != "Error", state["shaderDiagnostic"]
            if state["shaderReplacements"]:
                return state
            host.frames(12)
            return None
        state = wait(host, restored, 65)
        assert inputs.read_bytes() != BASELINE.encode()
        # Animation must also work before manually reopening the authoring graph.
        host.click("simulate")
        host.frames(16)
        x, y, w, h = show(host, "viewport.image")
        scene = [x+w/2-110, y+h/2-110, 220, 220]
        a = crop(capture(host, "restored-a"), scene)
        host.frames(11)
        b = crop(capture(host, "restored-b"), scene)
        motion = diff(a, b)
        assert motion > 500, motion
        host.edit("preview.stop")
        host.frames(10)
        show(host, "mg.overflow")
        doc = host.edit("mg.open", asset="assets:/Graph.azurematerial")
        assert doc["graph"]["nodes"][1]["kind"] == "StylizedToon"
        settled(host)
        assert host.edit("developer.describe")["shaderReplacements"] == state["shaderReplacements"]
    assert inputs.read_bytes() == BASELINE.encode()
    return dict(restoredMotion=motion, clearedOnExit=True)


def shader_test(host, project, profile, settled):
    activate(host)
    graph_menu(host, "mg.new")
    host.click("mg.assign")
    host.edit("document.save")
    initial = settled(host)
    assert initial["shaderProfile"] and host.edit("developer.describe")["shaderAvailable"]
    for kind, fields in (("UVScale", dict(scale=[2.0, 1.])),
                         ("UVScroll", dict(speed=[.83, 0.])),
                         ("Texture", dict(asset="assets:/tiles.png")),
                         ("Mix", {}), ("Fresnel", dict(power=2., bias=.02))):
        host.edit("mg.add", kind=kind, fields=fields)
    for source, dest, pin in ((3, 4, "uv"), (4, 5, "uv"), (5, 6, "a"), (1, 6, "b"), (7, 6, "t")):
        host.edit("mg.connect", **{"from": source, "to": dest, "pin": pin})
    results = {}
    for label, operation, args in (("PBR", "mg.connect", {"from": 6, "to": 2, "pin": "baseColor"}),
                                   ("Hold", "mg.patch", {"node": 4, "fields": {"speed": [0., 0.]}}),
                                   ("StylizedToon", "mg.output", {"kind": "StylizedToon"})):
        before = host.edit("developer.describe")
        results[label] = check_output(host, project, profile, settled, before, label, operation, args)
        if label == "Hold":
            host.edit("history.undo")
            assert settled(host)["graph"]["nodes"][3]["fields"]["speed"] == [.83, 0.]
    return results


def check_output(host, project, profile, settled, before, label, operation, args):
    config = json.loads(profile.read_text(encoding="utf-8"))
    start = time.monotonic()
    host.edit(operation, **args)
    doc = settled(host)
    material_elapsed = time.monotonic()-start
    fragment = project.parent/"MaterialGraphs"/(doc["asset"]+".frag")
    output = host.output/(label+".spv")
    subprocess.run([config["compiler"], str(fragment), "-o", str(output)], check=True, timeout=15)
    assert output.stat().st_size > 128

    def replaced():
        state = host.edit("developer.describe")
        assert state["shaderState"] != "Error", state["shaderDiagnostic"]
        if state["shaderReplacements"] > before["shaderReplacements"]:
            return state
        host.frames(12)
        return None

    if label == "PBR":
        state = wait(host, replaced, 65)
        assert state["shaderGeneration"] > before["shaderGeneration"]
    else:
        state = host.edit("developer.describe")
        assert state["shaderGeneration"] == before["shaderGeneration"]
        assert state["shaderState"] == "Idle", state["shaderDiagnostic"]
    assert not state["shaderDiagnostic"] and not doc["shaderDiagnostic"]
    settled(host)
    elapsed = time.monotonic()-start
    # Edit mode keeps simulation time at rest. The native simulation advances
    # the same clock for the scene and its preview views.
    host.click("simulate")
    host.frames(16)

    def motion(widget, phase):
        rect = show(host, widget)
        margin = 8
        if widget == "viewport.image":
            x, y, w, h = rect
            rect, margin = [x+w/2-110, y+h/2-110, 220, 220], 0
        name = "-".join((label, widget.replace(".", "-"), phase))
        a = crop(capture(host, name+"-a"), rect, margin)
        host.frames(11)
        b = crop(capture(host, name+"-b"), rect, margin)
        return diff(a, b)

    viewport = motion("viewport.image", "moving")
    ball = motion("mg.sphere", "moving")
    host.edit("preview.pause")
    host.frames(12)
    drift = motion("viewport.image", "paused")+motion("mg.sphere", "paused")
    assert drift < 20, drift
    host.edit("preview.stop")
    host.frames(8)
    if label == "Hold":
        assert viewport+ball < 20, (viewport, ball)
    else:
        assert viewport > 500 and ball > 25, (viewport, ball)
    assert host.edit("mg.describe")["graph"] == doc["graph"]
    return dict(viewportMotion=viewport, sphereMotion=ball, reloadSeconds=elapsed, materialSeconds=material_elapsed,
                pausedDrift=drift, generation=state["shaderGeneration"], programs=len(config["programs"]),
                fragmentBytes=output.stat().st_size)
