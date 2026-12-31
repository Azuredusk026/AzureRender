"""Run one workbench GPU batch through dispatch.py. Full mode requires an isolated project copy."""

import engine_paths
import argparse
import hashlib
import json
import math
from pathlib import Path
import time

from PIL import ImageChops

from artifact_maintenance import digest, real_path, write_json
from workbench_host import PATH_NAMES, check_pass_timings, editor, level_hashes, prepare, read, require


PATHS = (("separatePasses", "externalBarrier"), ("subpassGroup", "subpassDependency"),
         ("dynamicLocalReadGroup", "localReadByRegion"))


def validated_frame(client, label, path=None):
    """Allow a renderer switch and its timestamp readback to retire before examining the graph."""
    for _ in range(8):
        client.frames()
        frame = client.edit("graph.describe")
        graph = frame.get("graph") or {}
        order = graph.get("executionOrder", [])
        metrics = ("gpuFrame",) if path is None else ("gpuFrame", "gpuLocal", "cpuRecord")
        has_path = path is None or any(g["mode"] == PATHS[path][0] for g in graph.get("groups", []))
        if (order and has_path and all(len(frame[key]) >= 2 for key in metrics)
                and len(frame["passMs"]) > max(order) and any(frame["passMs"][i] > 0 for i in order)):
            break
    write_json(client.out / f"{label}-graph.json", frame)
    require(order and has_path, f"No active graph for {label}")
    measured = check_pass_timings(frame)
    require(frame["width"] > 0 and frame["height"] > 0 and frame["pipeline"] and frame["condition"], label)
    require(0 < frame["historyFrames"] <= 180, "Invalid history window")
    for key in ("gpuFrame", "gpuLocal", "cpuRecord"):
        require(len(frame[key]) + len(frame["missing"][key]) == frame["historyFrames"], key)
    require(frame["recordScope"] == frame["live"]["recordScope"], frame["live"])
    if path is not None:
        require(frame["recordScope"] == "local" and frame["path"] == PATH_NAMES[path],
                (label, frame["recordScope"], frame["path"]))
    for key in metrics:
        samples = frame[key]
        require(2 <= len(samples) <= 180 and all(math.isfinite(t) and t >= 0 for t in samples)
                and max(samples) > 0, (label, key, samples))
    require(graph["resources"], "Missing graph resources")
    for index, resource in enumerate(graph["resources"]):
        require(resource["id"] == index, "Resource ID does not match declaration order")
        if resource["firstUse"] is None:
            require(resource["lastUse"] is None, resource)
            continue
        require(0 <= resource["firstUse"] <= resource["lastUse"] < len(order), resource)
        require(not resource["transient"] or resource["slot"] is not None, resource)
    client.receipt["graphs"][label] = dict(submission=frame["submission"], path=frame["path"],
        condition=frame["condition"], executed=len(order), measured=len(measured),
        untimed=sorted(set(order) - set(measured)), samples={key: len(frame[key]) for key in metrics})
    return frame


def check_handoff(frame, path):
    graph = frame["graph"]
    mode, sync = PATHS[path]
    groups = [g for g in graph["groups"] if g["mode"] == mode and len(g["members"]) == 2
              and graph["passes"][g["members"][0]]["position"] is not None]
    require(groups, f"Missing live two-pass {mode} group")
    for group in groups:
        a, b = group["members"]
        producer, consumer = (graph["passes"][i] for i in (a, b))
        require(consumer["position"] == producer["position"] + 1, "Non-adjacent group")
        for index, item in enumerate((producer, consumer)):
            require(item["groupId"] == group["id"] and item["subpassIndex"] == index, item)
            require(0 <= frame["passMs"][item["id"]] < math.inf, "Missing group member timestamp")
        require(len(group["handoffs"]) == 1, group)
        handoff = group["handoffs"][0]
        require((handoff["from"], handoff["to"], handoff["sync"]) == (a, b, sync), handoff)
        require(handoff["inputs"] and bool(handoff["dependencyFlags"] & 1) == (path != 0), handoff)
        require(all(handoff[key] for key in ("srcStages", "dstStages", "srcAccess", "dstAccess")), handoff)
        for index, local in enumerate(handoff["inputs"]):
            resource = local["resource"]
            require(local["inputIndex"] == index and local["location"] >= 0, local)
            require(resource in producer["writes"] and resource in consumer["reads"], local)
            require(any((edge["from"], edge["to"], edge["resource"], edge["kind"], edge["sync"])
                        == (a, b, resource, "readAfterWrite", sync) for edge in graph["edges"]), handoff)
            barriers = [bar for bar in graph["barriers"] if bar["resource"] == resource
                        and bar["point"] == "beforePass" and bar["pass"] == b]
            require(len(barriers) == (1 if path == 0 else 0), (handoff, barriers))
            if barriers:
                require((barriers[0]["oldLayout"], barriers[0]["newLayout"]) == (2, 5), barriers)


def graph_checks(client):
    initial = validated_frame(client, "live")
    client.capture("workbench")
    client.edit("graph.view", frozen=True)
    frozen = client.edit("graph.describe")
    client.frames(8)
    same = client.edit("graph.describe")
    require(same["state"]["frozen"] and all(same[key] == frozen[key] for key in
            ("submission", "graph", "passMs", "gpuFrame", "gpuLocal", "cpuRecord")), "Freeze changed telemetry")
    client.edit("graph.pin")
    pinned = client.edit("graph.describe")
    require(len(pinned["pins"]) == 1, "Missing frozen pin")
    client.edit("graph.view", frozen=False, telemetry=True)
    client.frames(8)
    resumed = client.edit("graph.describe")
    require(resumed["submission"] > frozen["submission"] >= initial["submission"] and
            resumed["pins"] == pinned["pins"], "Resume failed or modified baseline")
    write_json(client.out / "resumed-graph.json", resumed)
    client.capture("telemetry")
    client.edit("graph.unpin", index=0)
    require(not client.edit("graph.describe")["pins"], "Unpin failed")
    client.edit("graph.view", telemetry=False)
    client.receipt["freeze"] = [initial["submission"], frozen["submission"], same["submission"],
                                 resumed["submission"]]


def same_pixels(first, other, label):
    require(first.size == other.size, (label, first.size, other.size))
    box = ImageChops.difference(first, other).getbbox()
    require(not box, f"{label} changed viewport pixels in {box}")


def render_paths(client, study):
    if study:
        client.edit("npr.preview", frozen=True, clean=True, time=0.0)
    client.edit("graph.view", hud=True)
    client.frames()
    if study:
        require("viewport.hud" in client.workspace()["widgets"], "Hidden toolbar suppressed the HUD")
    client.edit("graph.view", hud=False)
    require(client.edit("workbench.describe")["dynamicSupported"], "Full validation requires dynamic local read")
    conditions = []
    baseline = None
    for path, (mode, _) in enumerate(PATHS):
        values = client.edit("workbench.preview", values={"renderPath": path})
        require(values["values"]["renderPath"] == path, values)
        frame = validated_frame(client, mode, path)
        check_handoff(frame, path)
        if study:
            measured = client.edit("npr.describe")
            require(measured["path"] == path and measured["pathOverridden"], measured)
        client.edit("graph.pin")
        conditions.append(frame["condition"])
        image = client.capture(mode)
        client.receipt["graphs"][mode]["viewportRgbSha256"] = hashlib.sha256(image.tobytes()).hexdigest()
        if baseline is None:
            baseline = image
        else:
            same_pixels(baseline, image, mode)
    client.edit("graph.view", telemetry=True)
    client.frames()
    comparison = client.edit("graph.describe")
    write_json(client.out / "comparison-graph.json", comparison)
    require(len(set(conditions)) == 3 and [pin["condition"] for pin in comparison["pins"]] == conditions,
            "The three path baselines must retain their original conditions and order")
    client.capture("comparison")
    for index in (2, 1, 0):
        client.edit("graph.unpin", index=index)
    client.edit("graph.view", telemetry=False)
    client.edit("workbench.reset")
    if study:
        client.frames()
        measured = client.edit("npr.describe")
        require(not measured["pathOverridden"] and measured["path"] == measured["basePath"], measured)


def outline_checks(client):
    """Only the outline switch changes in this frozen study capture."""
    original = client.edit("npr.describe")
    require(original["frozen"] and original["clean"], "A stable, unobstructed viewport is required")
    base = client.edit("graph.describe")
    before = client.capture("outline-initial")
    changes = []
    for enabled in (not original["outline"], original["outline"]):
        study = client.edit("npr.preview", outline=enabled)
        client.frames(8)
        frame = client.edit("graph.describe")
        require(study["outline"] == enabled and frame["submission"] > base["submission"] and
                all(base[k] == frame[k] for k in ("pipeline", "path", "width", "height", "pins")),
                "The outline check changed an unrelated condition or did not publish new frames")
        restored = enabled == original["outline"]
        require((frame["condition"] == base["condition"]) == restored,
                ("Outline state missing from telemetry condition", base["condition"], frame["condition"]))
        image = client.capture("outline-restored" if restored else "outline-toggled")
        if restored:
            same_pixels(before, image, "Outline restore")
        else:
            require(image.size == before.size and ImageChops.difference(before, image).getbbox(),
                    "Outline switch did not affect the viewport")
        changes.append(dict(outline=enabled, condition=frame["condition"], submission=frame["submission"]))
    client.receipt["outline"] = changes


def animated_node(args):
    if args.node:
        return args.node
    project = read(args.project)
    mount, relative = project["startupScene"].split(":/", 1)
    entry = next(m for m in project["mounts"] if m["name"] == mount)
    root = args.project.parent
    directory = root / entry["path"]
    if "localPath" in entry and (root / entry["localPath"]).exists():
        directory = root / entry["localPath"]
    level = real_path(directory / relative)
    require(level.is_relative_to(root), "Startup level is outside the project")
    candidates = [node["id"] for node in read(level)["nodes"] if node.get("resourceId")
                  and "azure.animator" in node.get("components", {})]
    require(len(candidates) == 1, "Select an animated model with --node")
    return candidates[0]


def animation_checks(client, args):
    node = animated_node(args)
    client.edit("node.select", id=node)

    def inspect():
        return client.edit("animation.morph.describe", node=node)

    client.edit("animation.reset", node=node)
    steps = []
    for fps in (24, 30, 60):
        client.edit("animation.fps", node=node, fps=fps)
        client.edit("animation.step", node=node, frames=1)
        pose = inspect()
        require(pose["fps"] == fps and pose["frame"] == 1 and pose["total"] > 1 and
                math.isclose(pose["time"], 1/fps, abs_tol=1e-6), pose)
        steps.append({k: pose[k] for k in ("fps", "time", "frame", "total")})
        client.edit("animation.step", node=node, frames=-1)
        require(inspect()["frame"] == 0, "Step back failed")
    client.edit("history.undo")
    require(inspect()["frame"] == 1, "Step undo failed")
    client.edit("history.redo")
    require(inspect()["time"] == 0, "Step redo failed")
    client.receipt["steps"] = steps

    client.click("tab.animation")
    start = client.capture("frame-zero")
    client.click("animation.step-forward")
    require(inspect()["frame"] == 1, "Step button missed")
    advanced = client.capture("frame-one")
    require(start.size == advanced.size, "Frame step resized the viewport")
    bounds = ImageChops.difference(start, advanced).getbbox()
    require(bounds, "Frame step did not change the rendered pose")
    client.click("animation.step-back")
    require(inspect()["frame"] == 0, "Back button missed")
    same_pixels(start, client.capture("frame-back"), "Step back")
    client.click("animation.step-forward")
    require(inspect()["frame"] == 1, "Did not leave frame zero before reset")
    client.click("animation.reset")
    require(inspect()["time"] == 0, "Reset did not return to the start")
    same_pixels(start, client.capture("frame-reset"), "Frame reset")
    client.receipt["stepPixels"] = dict(fps=steps[-1]["fps"], changedBounds=bounds)
    client.edit("animation.morph.reset", node=node)
    targets = inspect()["targets"]
    brows = [t for t in targets if "brow" in t["name"].casefold() or "眉" in t["name"]]
    if not client.receipt["study"] and not brows and len(targets) == 2:
        brows = targets
    require(len(brows) == 2, ("Expected two brow targets", targets))
    client.frames()
    baseline = client.capture("zero-weights")
    changes = []
    first_morph = None
    for target in brows:
        index = target["index"]
        control = f"animation.morph.{index}"
        ws = client.workspace()
        x, y, w, h = ws["widgets"][control]
        panel = ws["panels"]["animation"]["rect"]
        require(panel[1] <= y and y+h <= panel[1]+panel[3], f"Slider outside animation panel: {control}")
        client.click(control, offset=[round(w * 0.39), 0])
        pose = inspect()
        weights = [t["weight"] for t in pose["targets"]]
        require(.7 < weights[index] <= 1 and sum(weights) == weights[index], pose)
        image = client.capture(f"morph-{index}")
        require(image.size == baseline.size, "Morph resized viewport")
        box = ImageChops.difference(baseline, image).getbbox()
        require(box, f"No pixel response to {control}")
        if first_morph is None:
            first_morph = image
        else:
            require(ImageChops.difference(first_morph, image).getbbox(), "Both sliders produced the same pose")
        changes.append(dict(target=target, weights=weights, changedBounds=box))
        client.edit("history.undo")
        require(all(t["weight"] == 0 for t in inspect()["targets"]), "Slider undo failed")
        client.edit("history.redo")
        require([t["weight"] for t in inspect()["targets"]] == weights, "Slider redo failed")
        client.click("animation.morph.reset")
        require(all(t["weight"] == 0 for t in inspect()["targets"]), "Reset All Morphs failed")
    client.receipt["morphs"] = changes
    same_pixels(baseline, client.capture("reset-weights"), "Morph reset")
    client.edit("animation.morph.preview", node=node, index=brows[0]["index"], weight=.5)
    result = client.edit("animation.expression.save", node=node, name="WorkbenchTest")
    file = args.project.parent / "config/expression-WorkbenchTest.json"
    require(result["path"] == "config/expression-WorkbenchTest.json" and read(file) == result["preset"], result)
    write_json(client.out / "expression.json", result)
    client.edit("history.undo")
    require(not file.exists(), "Expression export undo failed")
    client.edit("animation.clear", node=node)


def draft_checks(client, project):
    name = "Workbench Test"
    file = project.parent / "config/workbench-presets.json"
    fields = dict(exposure=.375, outline=.75, shadowRadius=4, skyRotation=45, localLightStrength=.625)
    state = client.edit("workbench.preview", values=fields)
    client.frames()
    require(client.query("render.exposure") == fields["exposure"] and state["active"], state)
    saved = client.edit("workbench.draft.save", name=name)
    data = read(file)
    require(data == {"schemaVersion": 1, "drafts": [{"name": name, "values": saved["values"]}]}, data)
    require(all(saved["values"][k] == v for k, v in fields.items()), saved)
    write_json(client.out / "draft.json", data)
    require(not client.edit("workbench.reset")["active"], "Reset did not release workbench values")
    client.frames()
    require(client.edit("workbench.draft.reload")["drafts"] == [name], "Draft reload failed")
    restored = client.edit("workbench.draft.apply", name=name)
    client.frames()
    require(restored["values"] == saved["values"] and client.query("render.exposure") == fields["exposure"],
            "Draft did not round trip")
    client.edit("history.undo")
    require(not client.edit("workbench.describe")["active"], "Draft undo failed")
    client.edit("history.redo")
    require(client.edit("workbench.describe")["values"] == saved["values"], "Draft redo failed")
    client.edit("workbench.reset")
    client.edit("workbench.draft.delete", name=name)
    require(read(file)["drafts"] == [], "Draft was not deleted")
    client.edit("history.undo")
    require(read(file) == data, "Draft deletion undo failed")
    client.receipt["draftSha256"] = digest(file)


def inside(rect, bounds):
    x, y, width, height = rect
    left, top, w, h = bounds
    return (width > 0 and height > 0 and left-1 <= x and top-1 <= y
            and x+width <= left+w+1 and y+height <= top+h+1)


def check_workspace(client, args, study):
    version = client.query("document.version")
    if args.mode == "layout":
        client.click("menu.View")
        client.click("menu.window.layout")
        client.click("layout.workbench")
    else:
        client.edit("workspace.preset", id="workbench")
    client.frames(10)
    require(client.query("document.version") == version, "Workspace change invalidated the document version")
    client.receipt["workspaceVersionPreserved"] = True
    ws = client.workspace()
    write_json(client.out / "layout.json", ws)
    require(ws["version"] == 4 and ws["preset"] == "workbench" and math.isclose(ws["dpi"], args.dpi, abs_tol=1e-6),
            (ws["version"], ws["preset"], ws["dpi"]))
    if args.english:
        require(ws["settings"]["editor.language"]["value"] == 1, "English editor catalog was not applied")
    require(Path(ws["project"]["path"]).samefile(args.project), ws["project"])
    panels = ws["panels"]
    right = ["environment", "inspector", "animation", "workbench-presets"]
    if study:
        right.append("npr-study")
    for name in ["render-graph", "viewport", *right]:
        panel = panels[name]
        require(panel["open"] and panel["docked"] and inside(panel["rect"], (0, 0, args.width, args.height)),
                (name, panel))
    view = panels["viewport"]["rect"]
    graph = panels["render-graph"]["rect"]
    require(view[1]+view[3] <= graph[1]+1, "Graph must be below the viewport")
    for name in right:
        require(view[0]+view[2] <= panels[name]["rect"][0]+1, (name, panels[name]))
    image = ws["image"]
    require(inside([image[k] for k in ("x", "y", "width", "height")], view), (image, view))
    client.receipt["layout"] = dict(viewport=view, graph=graph, image=image)


def resource_preview(client, frame, study):
    original = client.query("render.diagnosticView")
    preview = next(binding for binding in frame["previews"] if binding["mode"] != original)
    resource = preview["resource"]
    name = frame["graph"]["resources"][resource]["name"]
    client.click("graph.search")
    client.input("text", text=name)
    client.click(f"graph.resource.{resource}")
    require(client.edit("graph.describe")["state"]["canvas"]["selectedResource"] == resource,
            "Resource navigation did not resolve")
    before = client.capture("resource")
    version = client.query("document.version")
    client.click("graph.preview")
    require(client.query("document.version") == version, "Viewport diagnostic changed the document version")
    require(client.query("render.diagnosticView") == preview["mode"], "Preview did not change the viewport mode")
    after = client.capture("resource-preview")
    bounds = ImageChops.difference(before, after).getbbox()
    require(bounds, "Viewport did not respond to preview")
    client.edit("history.undo")
    client.frames()
    require(client.query("render.diagnosticView") == original, "Undo did not restore the viewport")
    if study:
        same_pixels(before, client.capture("resource-restored"), "Diagnostic undo")
    client.edit("history.redo")
    client.frames()
    require(client.query("render.diagnosticView") == preview["mode"], "Redo did not restore the preview")
    client.edit("history.undo")
    require(client.query("document.version") == version, "Viewport history changed the document version")
    client.click("graph.overview")
    client.receipt["preview"] = dict(name=name, original=original, **preview, changedBounds=bounds,
                                     versionPreserved=True)


def layout_input(client, study):
    if study:
        client.edit("npr.preview", clean=False, frozen=True)
    frame = validated_frame(client, "layout")
    ws = client.workspace()
    graph = ws["panels"]["render-graph"]["rect"]
    require("workbench.field.pipelineId" in ws["widgets"], "Workbench must start on non-destructive Draft Presets")
    for item in ("search", "freeze", "fit", "filters", "hud", "telemetry", "canvas"):
        rect = ws["widgets"]["graph." + item]
        require(inside(rect, graph), (item, rect, graph))

    def state():
        return client.edit("graph.describe")["state"]

    client.click("graph.freeze")
    require(state()["frozen"], "Freeze button missed")
    client.click("graph.freeze")
    require(not state()["frozen"], "Resume button missed")
    if not state()["hud"]:
        client.click("graph.hud")
    ws = client.workspace()
    hud = ws["widgets"]["viewport.hud"]
    require(state()["hud"] and inside(hud, [ws["image"][k] for k in ("x", "y", "width", "height")]), hud)
    client.capture("hud")
    client.click("graph.hud")
    require(not state()["hud"] and "viewport.hud" not in client.workspace()["widgets"], "HUD stayed visible")
    client.edit("graph.view", clean=True, hud=True)
    client.frames()
    widgets = client.workspace()["widgets"]
    require("viewport.hud" in widgets and "viewport.view-options" not in widgets,
            "Clean viewport must hide local controls independently of the HUD")
    require("mode.Hand" in widgets, "Global transform controls must stay available")
    client.edit("history.undo")
    require(not state()["clean"] and not state()["hud"], "Clean Viewport undo failed")

    before = state()
    client.click("graph.filters")
    for key in ("buffers", "transients", "barriers", "groups"):
        client.click("graph." + key)
        require(state()[key] != before[key], f"Filter click missed: {key}")
        client.click("graph." + key)
        require(state()[key] == before[key], f"Filter restore failed: {key}")
    client.input("key", key="Escape", down=True)
    client.input("key", key="Escape", down=False)
    client.click("graph.fit")
    fitted = state()["canvas"]
    client.input("mouse", target="graph.canvas", down=False)
    client.input("wheel", x=0, y=1)
    zoomed = state()["canvas"]
    require(zoomed["zoom"] > fitted["zoom"], (fitted, zoomed))
    for down, dx in ((True, 0), (True, 35), (False, 35)):
        client.input("mouse", target="graph.canvas", button="middle", offset=[dx, 0], down=down)
    moved = state()["canvas"]
    require(moved != zoomed and moved["zoom"] == zoomed["zoom"], "Middle drag did not pan the canvas")
    client.receipt["canvas"] = dict(fitted=fitted, zoomed=zoomed, moved=moved)

    index = frame["graph"]["executionOrder"][0]
    query = frame["graph"]["passes"][index]["name"]
    client.click("graph.search")
    client.input("text", text=query)
    require(state()["canvas"]["search"] == query, f"Search missed: {query}")
    client.click("graph.focus")
    client.click(f"graph.pass.{index}")
    require("graph.overview" in client.workspace()["widgets"], "Missing pass inspector")
    client.capture("inspector")
    client.click("graph.overview")
    resource_preview(client, frame, study)
    client.edit("graph.view", canvas={"search": query})
    client.frames()
    require(state()["canvas"]["focus"] == 0, "Pending camera request was not resolved")
    client.edit("history.undo")
    require(not state()["canvas"]["search"], "Resolving a camera request added a second undo step")
    client.click("graph.telemetry")
    require(state()["telemetry"], "Telemetry button missed")
    client.click("graph.pin")
    require(len(client.edit("graph.describe")["pins"]) == 1, "Pin button missed")
    ws = client.workspace()
    for item in ("graph.gpu-frame", "graph.gpu-local", "graph.cpu-record"):
        require(item in ws["widgets"], f"Missing chart: {item}")
    client.capture("pinned")
    client.click("graph.unpin.0")
    require(not client.edit("graph.describe")["pins"], "Remove pin button missed")
    client.click("graph.telemetry")
    version = client.query("document.version")
    for visible in (False, True):
        client.edit("workspace.panel", id="render-graph", visible=visible)
        client.frames()
        require(client.query("document.version") == version, "Panel visibility changed the document version")
        ws = client.workspace()
        require(ws["panels"]["render-graph"]["open"] == visible, "Panel visibility did not change")
        require(("graph.canvas" in ws["widgets"]) == visible, "Canvas visibility mismatch")
        if not visible:
            closed = client.edit("graph.describe")
            client.frames(12)
            require(client.edit("graph.describe") == closed, "A closed panel kept publishing frames")
            require("viewport.hud" not in ws["widgets"], "Closed graph still has a viewport HUD")
    reopened = validated_frame(client, "reopened")
    require(reopened["submission"] > closed["submission"], "Reopening did not resume graph capture")
    client.receipt["closeReopen"] = [closed["submission"], reopened["submission"]]
    client.receipt["panelVersionPreserved"] = True


def host_checks(client):
    """Exercise renderer publication, sampling allocations and session boundaries."""
    base = validated_frame(client, "original")
    controls = client.edit("workbench.describe")
    write_json(client.out / "catalog.json", controls)
    require(not controls["active"], "Unexpected initial overrides")
    sample = next(option for option in controls["pipelines"]
                  if option["pipelineId"] != base["pipeline"] and len(option.get("featureIds", [])) >= 2)
    initial = json.loads(client.query("render.sampling"))["quality"]
    original_exposure = client.query("render.exposure")
    exposure = .375 if original_exposure != .375 else .625

    def wait_for(label, predicate):
        for _ in range(145):
            client.frames(10)
            frame = client.edit("graph.describe")
            if predicate(frame):
                return validated_frame(client, label)
        raise AssertionError(f"{label} did not become active, last condition {frame['condition']}")

    client.edit("workbench.preview", values={"exposure": exposure})
    client.frames()
    require(client.query("render.exposure") == exposure, "Preview exposure did not take effect")
    client.edit("preview.play")
    client.frames()
    require(client.query("editor.playing") and client.query("render.exposure") != exposure,
            "Play inherited an editor override")
    playing = validated_frame(client, "playing")
    require(playing["submission"] > base["submission"], "No graph during play")
    client.edit("preview.stop")
    client.frames()
    require(not client.query("editor.playing") and client.query("render.exposure") == exposure,
            "Stop did not restore editor overrides")
    client.edit("workbench.apply-to-level")
    require(client.query("editor.dirty"), "Explicit level transaction did not change the document")
    client.edit("history.undo")
    require(not client.query("editor.dirty"), "Undo did not restore the level")
    client.edit("workbench.reset")
    client.frames()
    require(client.query("render.exposure") == original_exposure, "Reset did not restore level exposure")
    if "workbench.field.pipelineId" not in client.workspace()["widgets"]:
        client.click("tab.workbench-presets")
    client.click("workbench.field.pipelineId")
    client.click("workbench.pipeline." + sample["pipelineId"])
    loaded = wait_for("pipeline", lambda f: f["pipeline"] == sample["pipelineId"] and
                      all(name in f["condition"] for name in sample["featureIds"]))
    require(loaded["condition"] != base["condition"], "No renderer change")
    client.edit("graph.pin")
    client.capture("pipeline")
    removed = sample["featureIds"][-1]
    client.click("workbench.field.featureIds")
    client.click("workbench.feature." + removed)
    client.input("key", key="Escape", down=True)
    client.input("key", key="Escape", down=False)
    reduced = wait_for("feature", lambda f: f["pipeline"] == sample["pipelineId"] and
                       removed not in f["condition"])
    passes = lambda f: [f["graph"]["passes"][i]["name"] for i in f["graph"]["executionOrder"]]
    require(passes(loaded) != passes(reduced), "Feature removal did not change the recorded passes")
    client.edit("graph.pin")
    alternate = 2 if initial != 2 else 1
    client.edit("workbench.preview", values={"antiAliasing": alternate})
    sampled = wait_for("sampling", lambda f: f"AA {alternate} " in f["condition"])
    raster = json.loads(client.query("render.sampling"))
    require(raster["quality"] == alternate and raster["sceneExtent"] == [sampled["width"], sampled["height"]],
            ("Sampling allocation did not reach the graph", raster))
    require(len(sampled["pins"]) == 2 and sampled["pins"][0]["condition"] == loaded["condition"] and
            sampled["pins"][1]["condition"] == reduced["condition"], "Comparison conditions changed")
    client.edit("workbench.reset")
    reset = wait_for("restored", lambda f: f["condition"] == base["condition"])
    require(passes(reset) == passes(base) and json.loads(client.query("render.sampling"))["quality"] == initial,
            "Original render graph or sampling was not restored")
    # Exercise a feature independently of its bundled renderer. Both timestamps
    # of a scene pass must still have a single owner in a composed pipeline.
    client.edit("workbench.preview", values={"pipelineId": base["pipeline"], "featureIds": [removed]})
    mixed = wait_for("combined", lambda f: f["pipeline"] == base["pipeline"] and removed in f["condition"])
    require(passes(mixed) != passes(base), "Feature was absent from the combined graph")
    client.capture("combined")
    client.edit("workbench.reset")
    wait_for("uncombined", lambda f: f["condition"] == base["condition"])
    client.receipt["host"] = dict(pipeline=sample["pipelineId"], removed=removed, sampling=raster,
                                  passesBefore=passes(loaded), passesAfter=passes(reduced), combined=passes(mixed))


def pose_checks(client, args):
    """Read the configured project shots and check a reversible expression on the actual dock."""
    manifest = read(args.project.parent / "npr-study.json")
    key = manifest["posePreset"]["name"]
    file = args.project.parent / "config" / ("expression-" + key + ".json")
    before = digest(file)
    scenes = manifest["scenes"]
    require(0 < len(scenes) <= 4, "Use a study fixture with one to four shots")
    selected = args.pose_shots or list(range(1, len(scenes) + 1))
    completed = []
    client.receipt["pose"] = dict(name=key, sha256=before, shots=len(selected),
                                  requested=selected, completed=completed)
    for number in selected:
        scene = scenes[number - 1]
        opening_started = time.monotonic()
        client.edit("document.open", path=scene["file"])
        client.frames()
        require(client.edit("npr.describe")["scene"] == scene["file"], "Wrong pose document")
        opened = time.monotonic()
        node = scene["subject"]
        check = lambda: client.edit("animation.morph.describe", node=node)["preview"]
        toggle = manifest["posePreset"].get("showToggle", False)
        require(not check() and ("npr.pose-preset" in client.workspace()["widgets"]) == toggle,
                "Unexpected pose override or toggle visibility")
        content = client.query("document.contentHash")
        client.edit("npr.preview", frozen=True, clean=True, time=scene["initialTime"])
        client.frames()
        label = f"shot-{number}"
        original = client.capture(label + "-source")
        if toggle:
            client.click("npr.pose-preset")
        else:
            client.edit("animation.expression.preview", node=node, name=key)
            client.frames()
        require(check() == key, "Preset control did not change the expression")
        preview = client.capture(label + "-preview")
        if manifest.get("editorChrome") == "study" and not toggle:
            same_pixels(original, preview, "The packaged pose must already match the preset")
        else:
            require(preview.size == original.size and ImageChops.difference(original, preview).getbbox(), label)
        client.edit("history.undo")
        client.frames()
        require(not check(), "Preset undo failed")
        same_pixels(original, client.capture(label + "-undo"), "Expression undo")
        client.edit("history.redo")
        client.frames()
        require(check() == key, "Preset redo failed")
        same_pixels(preview, client.capture(label + "-redo"), "Expression redo")
        if scene["animate"]:
            client.click("npr.freeze")
            animation_start = client.edit("npr.describe")["seconds"]
            client.frames(12)
            require(check() == key and client.edit("npr.describe")["seconds"] != animation_start,
                    "The expression stopped idle playback")
            client.click("npr.freeze")
            for sample in (.25, .75):
                client.edit("npr.preview", frozen=True, time=scene["seconds"] * sample)
                client.frames()
                client.capture(label + "-motion-" + str(int(100 * sample)))
        if toggle:
            client.click("npr.pose-preset")
        else:
            client.edit("animation.expression.preview", node=node)
        require(not check() and client.query("document.contentHash") == content and not client.query("editor.dirty"),
                "Pose preview leaked into level state")
        completed.append(dict(shot=number, scene=scene["file"], openSeconds=round(opened - opening_started, 3),
                              checkSeconds=round(time.monotonic() - opened, 3),
                              viewportRgbSha256=hashlib.sha256(original.tobytes()).hexdigest()))
    require(digest(file) == before, "Preset contents changed")
    client.edit("document.open", path=scenes[0]["file"])
    client.frames()


def run(client, args):
    ids = {descriptor["id"] for descriptor in client.call("describe")["edits"]}
    study = "npr.describe" in ids and client.edit("npr.describe")["active"]
    original = client.query("document.contentHash")
    require(not client.query("editor.dirty"), "Project opened dirty")
    client.receipt.update(contentHashBefore=original, study=study)
    if args.mode == "pose":
        require(study, "Pose checks require a project-supplied study preset")
        pose_checks(client, args)
    if args.mode != "study":
        check_workspace(client, args, study)
    if args.mode == "study":
        from npr_study_checks import check_study
        check_study(client, args)
    elif args.mode == "layout":
        layout_input(client, study)
    elif args.mode == "paths":
        render_paths(client, study)
    elif args.mode == "host":
        host_checks(client)
    else:
        graph_checks(client)
        if args.mode == "full":
            render_paths(client, study)
            if study:
                outline_checks(client)
            animation_checks(client, args)
            draft_checks(client, args.project)
    client.frames()
    client.receipt["contentHashAfter"] = client.query("document.contentHash")
    require(client.receipt["contentHashAfter"] == original and not client.query("editor.dirty"),
            "Session controls changed document content or marked the level dirty")
    write_json(client.out / "final-workspace.json", client.workspace())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, required=True)
    parser.add_argument("--project", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--mode", choices=("graph", "full", "layout", "paths", "host", "pose", "study"), default="graph")
    parser.add_argument("--pose-shot", dest="pose_shots", type=int, action="append", choices=range(1, 5),
                        help="Check this one-based shot in pose mode. Repeat to select more. Default: all shots.")
    parser.add_argument("--study-layout-only", action="store_true",
                        help="Check the study layout and workspace controls without repeating stage pixel comparisons")
    parser.add_argument("--node", help="Animated model ID for full checks when multiple animators are present")
    parser.add_argument("--width", type=int, default=1920)
    parser.add_argument("--height", type=int, default=1080)
    parser.add_argument("--dpi", type=float, default=1)
    parser.add_argument("--validation", action="store_true")
    parser.add_argument("--english", action="store_true", help="Use the English editor catalog")
    parser.add_argument("--profile", action="store_true", help="Compare CLI and live per-pass timestamps")
    parser.add_argument("--timeout", type=int, default=135, help="Total wall time including startup and shutdown")
    args = parser.parse_args()
    if args.pose_shots and (args.mode != "pose" or len(set(args.pose_shots)) != len(args.pose_shots)):
        parser.error("Use distinct --pose-shot numbers with --mode pose")
    if args.study_layout_only and args.mode != "study":
        parser.error("Use --study-layout-only with --mode study")
    if args.width <= 0 or args.height <= 0 or not .75 <= args.dpi <= 3 or args.timeout < 30:
        parser.error("Expected positive dimensions, DPI 0.75 to 3 and timeout >= 30 seconds")
    start = time.monotonic()
    prepare(args)
    receipt = dict(schemaVersion=1, mode=args.mode, passed=False, actions=[], graphs={}, captures={},
                   scriptSha256=digest(Path(__file__)), hostSha256=digest((engine_paths.TOOLS / 'workbench_host.py')))
    if args.mode == "study":
        receipt["studyLayoutOnly"] = args.study_layout_only
        receipt["studyChecksSha256"] = digest((engine_paths.TOOLS / 'npr_study_checks.py'))
    try:
        receipt["levelsBefore"] = level_hashes(args.project)
        try:
            with editor(args, receipt, start + args.timeout) as client:
                run(client, args)
        finally:
            receipt["levelsAfter"] = level_hashes(args.project)
            receipt["filesUnchanged"] = receipt["levelsAfter"] == receipt["levelsBefore"]
        require(receipt["filesUnchanged"], "Project or level bytes changed")
        receipt["passed"] = True
    except BaseException as error:
        receipt["error"] = f"{type(error).__name__}: {error}"
        raise
    finally:
        receipt["seconds"] = round(time.monotonic() - start, 3)
        write_json(args.output / "run.json", receipt)
    print(f"Workbench {args.mode} passed in {receipt['seconds']} s. {args.output / 'run.json'}")


if __name__ == "__main__":
    main()
