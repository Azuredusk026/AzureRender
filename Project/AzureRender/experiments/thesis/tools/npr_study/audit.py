"""Audit the editor recording, Vulkan trace and real host intervals independently."""
import argparse
import csv
import hashlib
import json
import math
from pathlib import Path
from statistics import median

PATHS = ["traditional", "subpasses", "dynamic"]


def read(file):
    return json.loads(file.read_text(encoding="utf-8-sig"))


def check(valid, message):
    if not valid:
        raise ValueError(message)


def stats(values):
    ordered = sorted(values)
    n = len(values)
    check(n and all(math.isfinite(v) and v >= 0 for v in values), "No valid sample series")
    return dict(count=n, medianMs=median(ordered), p95Ms=ordered[math.ceil(n*.95)-1],
                p99Ms=ordered[math.ceil(n*.99)-1], maxMs=ordered[-1])


def intervals(values):
    result = stats(values)
    result.update(over16_67ms=sum(v > 1000/60 for v in values),
                  over33_33ms=sum(v > 1000/30 for v in values),
                  rateHz=1000*len(values)/sum(values))
    return result


def audit_trace(replay):
    check(replay["status"] == "passed", "RenderDoc replay incomplete")
    traces = replay["traces"]
    check(len(traces) == 3 and len({t["sha256"] for t in traces}) == 3, "Need three distinct RDCs")
    records = []
    material_reference = pixels_reference = post_reference = geometry_reference = None
    for mode, trace in enumerate(traces):
        check(not trace["messages"], "Inspect replay diagnostics")
        a, b, c = trace["stages"]
        materials = trace["materials"]
        # Compare actual shader bytecode and draw geometry across paths.
        geometry = trace["beforeMaterials"] + materials
        check(len(trace["beforeMaterials"]) >= 5 and len(materials) == 12, "Incomplete character geometry")
        workload = [(m["vertexSha256"], m["fragmentSha256"], m["indices"], m["instances"], m["indexed"])
                    for m in geometry]
        check(all(v and len(v)==64 and count and instances for v, _, count, instances, _ in workload),
              "Missing vertex program or geometry")
        check([[m["event"], m["indices"], m["instances"], m["indexed"]] for m in geometry] ==
              [draw for draw in trace["draws"] if draw[0] < a["event"]], "Draw event and program mapping")
        if mode == 0:
            geometry_reference = workload
        check(workload == geometry_reference, "Geometry or shader program differs before lighting")
        signature = [(m["fragmentSha256"], m["indices"], m["instances"]) for m in materials]
        check(len(signature) > 1 and all(s and n and k for s, n, k in signature), "No material workload")
        pixels = [item["pixelsSha256"] for item in (a, b, c)]
        post = [b["fragmentSha256"], c["fragmentSha256"]]
        if mode == 0:
            material_reference, pixels_reference, post_reference = signature, pixels, post
        check(material_reference == signature, "Material shaders or indexed draws differ")
        check(post == post_reference, "Post-processing programs differ")
        check(pixels == pixels_reference, "Full-resolution images diverge")
        check(len(set(pixels)) == 3 and all(len(d) == 64 for d in pixels), "Missing distinct outputs")
        check([s["bytes"] for s in (a, b, c)] == [1920*1080*n for n in (8, 8, 4)], "Target byte count")
        check(all(s["textureExtent"] == [1920, 1080] for s in (a, b, c)), "Output extent")
        check([s["format"] for s in (a, b, c)] == ["R16G16B16A16_FLOAT"]*2 + ["B8G8R8A8_SRGB"],
              "Unexpected texture formats")
        check(a["event"] < b["event"] < c["event"], "Outline and resolve order")
        bindings = sorted(a["inputs"], key=lambda x: x["binding"])
        check([(v["set"], v["binding"]) for v in bindings] == [(0, 0), (0, 1)], "Lighting bindings")
        check(all(v["inputAttachment"] == bool(mode) for v in bindings), "Wrong shader input type")
        ops = trace["operations"]
        names = [name for _, name in ops]
        check("vkCmdDispatch" in names, "Compute skinning workload unavailable")
        between = [(i, name) for i, name in ops if materials[-1]["event"] < i < a["event"]]
        if mode == 0:
            check(not a["dynamic"] and not a["attachments"] and a["subpass"] == 0, "Traditional render pass")
            check([n for _, n in between] == ["vkCmdEndRenderPass", "vkCmdBeginRenderPass"],
                  "Traditional producer and consumer must use separate passes")
            check(all(v["type"].endswith(".ImageSampler") for v in bindings), "Traditional sampler pair")
        if mode == 1:
            check(not a["dynamic"] and a["subpass"] == 1 and a["attachments"] == [0, 2], "Subpass inputs")
            check([n for _, n in between] == ["vkCmdNextSubpass"], "Subpass dependency")
        if mode == 2:
            check(a["dynamic"] and a["indices"] == [0, 1, 4294967295, 4294967295] and
                  a["locations"] == [0, 1, 2, 3], "DRLR input/output mapping")
            check(names.count("vkCmdBeginRendering") == 1 and names.count("vkCmdEndRendering") == 1,
                  "Dynamic rendering scope")
            check(names.index("vkCmdBeginRendering") < names.index("vkCmdSetRenderingAttachmentLocations") <
                  names.index("vkCmdSetRenderingInputAttachmentIndices") < names.index("vkCmdEndRendering"),
                  "DRLR mapping commands")
            relevant = [bar for bar in trace["barriers"] if materials[-1]["event"] < bar["event"] < a["event"]]
            check(len(relevant) == 1 and relevant[0].get("dependencyFlags", 0) & 1 and
                  relevant[0].get("srcStageMask", 0) & 1024 and relevant[0].get("memoryBarrierCount") == 1,
                  "Missing BY_REGION color-output barrier")
        records.append(dict(path=PATHS[mode], capture=trace["file"], sha256=trace["sha256"],
                            materialEvents=[m["event"] for m in materials], transition=between,
                            lighting=a["event"], outline=b["event"], resolve=c["event"],
                            indexedDraws=len(materials), beforeMaterials=len(trace["beforeMaterials"]),
                            lightingProgram=a["fragmentSha256"], drawCount=len(trace["draws"])))
    check(len({r["lightingProgram"] for r in records}) == 3, "Three lighting modules required")
    return dict(renderDoc=replay["version"], paths=records, materialPrograms=len(set(v[0] for v in signature)),
                materialDraws=signature, pixelsSha256=pixels_reference, commonPostSha256=post_reference)


def viewport(root, *, native=False):
    import numpy as np
    from PIL import Image
    runtime = read(root / "runtime.json")
    workspace = runtime["editorWorkspace"]
    study = runtime["nprStudy"]
    check(not workspace["uiErrors"] and not workspace["dirty"], "Editor error or modified project")
    if native:
        check(not study["recordedFrames"] and not any(study["lightingDraws"]), "Native renderer required")
    else:
        check((study["width"], study["height"]) == (1920, 1080), "Render target size")
    x, y, w, h = [round(workspace["image"][key]) for key in ("x", "y", "width", "height")]
    check(w > 500 and h > 280, "Viewport unavailable")
    folder = root / "frames" if (root / "frames").exists() else root / "capture"

    def pixels(index):
        with Image.open(folder/f"frame_{index:06d}.png") as source:
            im = np.asarray(source)[y:y+h, x:x+w, :3].copy()
            check(im.shape == (h, w, 3), "Truncated image")
            return im

    def diff(first, second):
        return int(np.count_nonzero(np.any(pixels(first) != pixels(second), axis=-1)))

    return study, [x, y, w, h], pixels, diff


def audit_material(root, reference):
    import numpy as np
    current, native = read(root/"run.json"), read(reference/"run.json")
    check([native["mode"], current["mode"]] == ["reference", "material"], "Supply the native reference pair")
    check(all(row["status"] == "ran" for row in (current, native)), "Both captures must finish")
    for key in ("editorSha256", "settingsSha256", "inputsSha256", "studySha256"):
        check(current[key] == native[key], "Mismatch in " + key)
    for name in current["levels"]:
        local_doc = read(root/"native/assets"/name)
        native_doc = read(reference/"native/assets"/name)
        check(not local_doc["renderSettings"]["background"], "Align both backdrops before comparison")
        check(local_doc["renderSettings"]["pipelineId"] == "character.npr" and
              native_doc["renderSettings"]["pipelineId"] == "character", "Renderer identity")
        local_doc["renderSettings"]["pipelineId"] = "character"
        check(local_doc == native_doc, "Scene content differs")
    material, box, pixels, _ = viewport(root)
    original, original_box, reference_pixels, _ = viewport(reference, native=True)
    check(box == original_box and material["lightingDraws"] == [7, 4, 9], "Viewport or path workload")
    for sample in [original, material]:
        check(sample["frozen"] and sample["seconds"] == .7 and sample["outline"] and
              sample["scene"].endswith("03-paths.azurelevel"), "Frozen reference required")
    check(material["layer"] == 1, "Compare raw material before extra light bands")
    results = []
    for path, frame in enumerate((5, 9, 13)):
        a, b = reference_pixels(frame), pixels(frame)
        delta = np.abs(a.astype(np.int16) - b.astype(np.int16))
        results.append(dict(path=PATHS[path], frame=frame, mismatchedPixels=int(np.any(delta!=0,axis=2).sum()),
                            maxChannelError=int(delta.max()), meanChannelError=float(delta.mean()),
                            referenceSha256=hashlib.sha256(a.tobytes()).hexdigest(),
                            actualSha256=hashlib.sha256(b.tobytes()).hexdigest()))
    check(len({v["referenceSha256"] for v in results}) == 1, "Reference drift")
    check(all(not item["mismatchedPixels"] for item in results), "Material differs from native: " + str(results))
    return dict(viewport=box, lightingDraws=material["lightingDraws"], comparison=results)


def audit_images(root):
    study, box, pixels, diff = viewport(root)
    check(study["lightingDraws"] == [32, 4, 4], "Unexpected draw distribution")
    changes = [diff(6, i) for i in (8, 10, 12, 14, 16, 18)]
    check(all(n > 128 for n in changes), "View or outline control did not affect the render")
    check(diff(5, 6) == 0, "Detail pose did not freeze")
    check(diff(1, 3) > 128, "Portrait pose did not advance")
    identical = [diff(22, i) for i in (26, 30, 33)]
    check(not any(identical), "Path comparison is not pixel-identical")
    return dict(viewport=box, changedPixelsVsDetail=changes, pathMismatches=identical,
                idleChangedPixels=diff(1, 3), finalRgbSha256=hashlib.sha256(pixels(22).tobytes()).hexdigest(),
                lightingDraws=study["lightingDraws"])


def audit_matrix(root):
    study, box, pixels, diff = viewport(root)
    check(study["scene"].endswith("03-paths.azurelevel") and study["frozen"] and
          study["seconds"] == .7 and study["path"] == 2 and study["layer"] == 5 and not study["outline"],
          "Unexpected final state of the frozen comparison")
    check(study["lightingDraws"] == [27, 24, 28], "Missing path in layer matrix")
    rows = []
    for i in range(12):
        # Action IDs start at 1. The capture sequence starts with frame_000000.png.
        frame = 3 + 6*i
        cross = [diff(frame, frame + k) for k in (2, 4)]
        drift = [diff(frame+k, frame+k+1) for k in (0, 2, 4)]
        check(not any(cross) and not any(drift), f"Path mismatch or drift at frame {frame}")
        rows.append(dict(layer=i%6, outline=i < 6, frames=[frame, frame+2, frame+4],
                         commands=[frame+1, frame+3, frame+5],
                         crossPathMismatches=cross, driftMismatches=drift,
                         sha256=hashlib.sha256(pixels(frame).tobytes()).hexdigest()))
    check(len({item["sha256"] for item in rows[:6]}) == 6, "Diagnostics were not distinct")
    check(diff(3, 39) > 128, "Outline toggle has no effect on final view")
    return dict(viewport=box, cases=rows, lightingDraws=study["lightingDraws"],
                outlineChangedPixels=diff(3, 39))


def audit_ui(root):
    study, box, pixels, diff = viewport(root)
    check(study["scene"].endswith("03-paths.azurelevel") and study["path"] == 2 and study["frozen"],
          "Path scene was not selected by the panel")
    check(all(study["lightingDraws"]), "Missing UI path")
    check(not diff(6, 7), "Pose did not freeze")
    check(all(diff(17, n) > 128 for n in [21, 25, 29, 33, 41]), "View buttons did not update")
    check(not diff(52, 56) and not diff(52, 60), "Switching paths changed the frozen shot")
    return dict(viewport=box, finalScene=study["scene"], finalPath=study["path"],
                lightingDraws=study["lightingDraws"], frozen=study["frozen"])


def presentation(present, count, changes):
    # Do not bridge gaps or borrow host timing for absent display events.
    series = present["series"]
    check(0 <= present["complete"] <= present["requests"] <= count and
          len(series) == min(present["complete"], 8192), "Presentation counts")
    check(present["skipped"] + present["requests"] <= count, "Duplicate presentation attempt")
    if series:
        check(present["stage"] in ("first-pixel-out", "first-pixel-visible"), "Unknown stage")
    records = {}
    for item in series:
        frame = item["frame"]
        check(1 <= frame <= count and frame not in records and item["ns"] >= 0, "Invalid presentation ID or time")
        records[frame] = item
    zero = sorted(k for k, v in records.items() if not v["ns"])
    gaps = sorted(set(range(1, count+1)) - set(records))
    domain = ("generation", "domain", "domainId", "epoch")
    breaks, nonmonotonic, deltas = [], [], {}
    for i in range(2, count+1):
        a, b = records.get(i-1), records.get(i)
        if not a or not b or not a["ns"] or not b["ns"]:
            continue
        if any(a[k] != b[k] for k in domain):
            breaks.append(i)
        elif b["ns"] <= a["ns"]:
            nonmonotonic.append(i)
        else:
            deltas[i] = (b["ns"] - a["ns"]) / 1e6
    # Consecutive observed outputs include time spent across unavailable reports.
    # Never interpolate that gap or give it to a single missing frame.
    observed, spans = [], []
    previous = None
    for i in sorted(records):
        event = records[i]
        if not event["ns"]:
            continue
        if previous and all(previous[k] == event[k] for k in domain) and previous["ns"] < event["ns"]:
            gap = (event["ns"] - previous["ns"])/1e6
            observed.append(gap)
            if previous["frame"] != i-1:
                spans.append(dict(first=previous["frame"], last=i, intervalMs=gap))
        previous = event
    warm = [v for i,v in deltas.items() if i > 120]
    windows = [{"frame": item["frame"], "window": [deltas.get(i) for i in range(item["frame"]-2, item["frame"]+5)]}
               for item in changes]
    return dict(status=present["status"], stage=present["stage"], requests=present["requests"],
                complete=present["complete"], skipped=present["skipped"], missing=gaps, unavailable=zero,
                changedDomain=breaks, nonIncreasing=nonmonotonic, switchWindows=windows,
                observed=intervals(observed) if observed else None, gapsBetweenObservations=spans,
                usableIntervals=len(deltas), uninterrupted=len(deltas) == count-1,
                adjacent=intervals(list(deltas.values())) if deltas else None,
                after120Adjacent=intervals(warm) if warm else None)


def audit_pace(root):
    run = read(root/"run.json")
    report = read(root/"timing.json")
    live = read(root/"runtime.json")["nprStudy"]
    actions = read(root/"actions.json") if (root/"actions.json").is_file() else []
    with (root/"timing.csv").open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    result = timing_summary(run, report, live, rows, actions)
    if "presentMon" in run and (run["presentMon"].get("exitCode") != 0 or not (root/"present.csv").is_file()):
        result["presentMon"] = {"status": "unavailable", "exitCode": run["presentMon"].get("exitCode")}
    elif "presentMon" in run:
        with (root/"present.csv").open(encoding="utf-8-sig", newline="") as stream:
            rows = list(csv.DictReader(stream))
        check(rows and all(int(row["ProcessID"]) == run["pid"] for row in rows), "PresentMon PID")
        displayed = [float(row["MsBetweenDisplayChange"]) for row in rows
                     if row.get("Dropped") == "0" and float(row["MsBetweenDisplayChange"]) > 0]
        result["presentMon"] = {"captured": len(rows), "dropped": sum(r.get("Dropped") == "1" for r in rows),
                                "display": intervals(displayed) if displayed else None}
    return result


def timing_summary(run, report, live, rows, actions):
    check(run["status"] == "ran" and run["mode"] == "pace", "Use a completed pacing run")
    check((report["sceneWidth"],report["sceneHeight"]) == (1920,1080) and
          report["objectShadowPrepared"] and report["faceSdfTextures"] and report["skinnedVertices"] and
          report["computeSkinningPreparedDispatches"], "Full study workload unavailable")
    check((live["width"], live["height"]) == (1920, 1080), "Render target size")
    check("--capture-dir" not in run["command"] and "--fixed-frame-step" not in run["command"],
          "Screenshot or fixed-step rehearsal")
    path_names = []
    count = live["recordedFrames"]
    check(report["samples"] == count == len(rows), "Missing whole-frame GPU query")
    check([int(row["frame"]) for row in rows] == list(range(1, count+1)), "Frame identities lost")
    for row in rows:
        check(row["renderPath"] in PATHS, "Unknown submitted path")
        path_names.append(row["renderPath"])
    whole = [float(row["frameMs"]) for row in rows]
    check(all(ms > 0 and math.isfinite(ms) for ms in whole), "Invalid GPU frame time")
    check(abs(sum(whole)/len(whole) - report["totalAverageMs"]) < .00001, "GPU timing summary")
    check([s["serial"] for s in live["retired"]] == list(range(1,count-1)), "Missing local serial")
    expected_counts = [path_names.count(p) for p in PATHS]
    check(expected_counts == live["lightingDraws"], "CSV path and submitted draw counts differ")
    check(report["renderPath"] == ("mixed" if len(set(path_names)) > 1 else path_names[-1]), "Path summary")
    for sample in live["retired"]:
        check(sample["path"] in range(3) and sample["recordingMs"] >= 0 and
              (sample["gpuMs"] is None or sample["gpuMs"] >= 0), "Invalid local result")
        check(PATHS[sample["path"]] == path_names[sample["serial"]-1], "Wrong in-flight query label")
        check((sample["width"], sample["height"]) == (1920, 1080), "Load changed during run")
    pacing = report["framePacing"]
    frames = pacing["presentReturnFrames"]
    data = pacing["presentReturnIntervalsMs"]
    check(len(frames) == len(data) and frames == list(range(2, count+1)), "Missing or repeated present")
    check(count > 120 and len(live["retired"]) == count-2, "Expected exactly two in-flight slots")
    changes = []
    active = "traditional"
    last = 1
    for action in actions:
        frame = action["frame"]
        check(last <= frame <= count and all(p==active for p in path_names[last-1:frame-1]), "Unexpected mid-run change")
        params = action["parameters"]
        changes.append({"frame": frame, "target": params, "window": data[max(0, frame-4):frame+3],
                        "gpuWindow": whole[max(0, frame-3):frame+4]})
        if action["operation"] == "npr.preview" and "path" in params:
            active = PATHS[params["path"]]
        elif action["operation"] == "document.open":
            active = "traditional"
        check(path_names[frame-1] == active, "Path change was delayed")
        last = frame
    check(all(p == active for p in path_names[last-1:]), "Path changed after last action")
    retired = live["retired"]
    measurements = {}
    for i, path in enumerate(PATHS):
        group = [s for s in retired if s["path"] == i and s["serial"] > 120]
        if group:
            gpu = [s["gpuMs"] for s in group if s["gpuMs"] is not None]
            measurements[path] = {"cpuRecording": stats([s["recordingMs"] for s in group]),
                                  "gpu": stats(gpu) if gpu else None}
    result = dict(device=report["gpu"], frames=count, lightingDraws=expected_counts, pathChanges=changes,
                  maxRate=pacing["maximumRate"], presentMode=pacing["presentMode"], vsync=pacing["vsync"],
                  gpuFrame=stats(whole), after120GpuFrame=stats(whole[120:]),
                  allPresentReturns=intervals(data), after120PresentReturns=intervals(data[119:]),
                  after120MaterialAndLighting=measurements, visible=run["visible"])
    if "--present-timing" in run["command"]:
        check(run["visible"] and report.get("presentTiming"), "Missing presentation result")
        result["presentation"] = presentation(report["presentTiming"], count, changes)
    cpu = report["cpuFrame"]
    check(cpu["completedFrames"] == count and cpu["sampleOffsetFrame"] == 0, "Partial CPU history")
    for key in ("workSamplesMs","totalSamplesMs","waitSamplesMs","workStagesMs"):
        check(len(cpu[key]) == count, "Missing CPU sample series")
    stalls = []
    for frame, ms in zip(frames, data):
        if ms > 1000/30:
            i = frame-1
            stalls.append(dict(frame=frame, hostMs=ms, gpuMs=whole[i], cpuWaitMs=cpu["waitSamplesMs"][i],
                               cpuWorkMs=cpu["workSamplesMs"][i], deltaToCpuMs=ms-cpu["totalSamplesMs"][i],
                               nearestChange=min((abs(frame-c["frame"]) for c in changes), default=None)))
    result["over33ms"] = stalls
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["images", "ui", "matrix", "material", "pace", "replay"])
    parser.add_argument("directory", type=Path)
    parser.add_argument("--output", type=Path)
    parser.add_argument("--reference", type=Path)
    args = parser.parse_args()
    if args.mode == "material" and not args.reference:
        parser.error("Use --reference with the native renderer recording")
    audits = {"material": lambda d: audit_material(d, args.reference),
              "replay": lambda d: audit_trace(read(d/"replay.json")), "pace": audit_pace,
              "ui": audit_ui, "matrix": audit_matrix, "images": audit_images}
    result = {"schemaVersion": 1, "mode": args.mode, "status": "passed", **audits[args.mode](args.directory)}
    report = json.dumps(result, ensure_ascii=False, indent=2)
    if args.output:
        with args.output.open("x", encoding="utf-8") as stream:
            stream.write(report + "\n")
    else:
        print(report)


if __name__ == "__main__":
    main()
