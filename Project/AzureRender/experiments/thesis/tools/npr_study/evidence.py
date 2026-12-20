"""Create an offline, asset-free receipt of actual project rehearsals."""
import argparse
import csv
import gzip
import hashlib
import json
import re
from pathlib import Path, PureWindowsPath

from audit import (audit_images, audit_material, audit_matrix, audit_pace, audit_trace, audit_ui,
                   check, presentation, read, timing_summary)

HERE = Path(__file__).resolve().parent
PROJECT = HERE.parents[3]/"projects/npr-study"
TIMING_KEYS = (
    "gpu", "width", "height", "samples", "timestampPeriodNanoseconds", "totalAverageMs",
    "sceneWidth", "sceneHeight", "renderPath", "framePacing", "presentTiming", "gpuPassTimings",
    "sceneTriangles", "skinnedVertices", "faceSdfTextures", "materialClassPipelineCount",
    "objectShadowPrepared", "snapshotRasterizationSamples", "jointCapacity", "computeSkinningPreparedDispatches",
)
CPU_KEYS = ("completedFrames", "sampleOffsetFrame", "workStageColumns", "workSamplesMs",
            "waitSamplesMs", "totalSamplesMs", "workStagesMs")
JOBS = ("live", "screen", "sustained", "profile", "probe", "probeClock")
IMAGES = ("images", "valid", "ui", "matrix", "native3", "material3")


def sha(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1048576), b""):
            digest.update(block)
    return digest.hexdigest()


def save(path, data):
    text = json.dumps(data, ensure_ascii=False, indent=None if path.suffix==".gz" else 2, allow_nan=False)
    check(not re.search(r"(?<![a-zA-Z])[a-zA-Z]:[\\/]", text), "Drive path in archive")
    encoded = (text+"\n").encode()
    with path.open("xb") as stream:
        stream.write(gzip.compress(encoded, mtime=0) if path.suffix==".gz" else encoded)


def unpack(path):
    if path.suffix == ".gz":
        return json.loads(gzip.decompress(path.read_bytes()))
    return read(path)


def metadata(folder):
    run = read(folder/"run.json")
    check(run["status"] == "ran" and not run["uiErrors"], "Incomplete run: "+folder.name)
    safe = {k: v for k, v in run.items() if k not in ("command", "pid", "study", "presentMon")}
    safe["command"] = [PureWindowsPath(i).name if PureWindowsPath(i).is_absolute() else i for i in run["command"]]
    safe["rawSha256"] = {f.name: sha(f) for f in sorted(folder.glob("*.json"))
                         if f.stem in ("run", "runtime", "timing", "capture", "replay", "actions", "widgets")}
    return safe


def timing(folder):
    report = read(folder/"timing.json")
    data = {key: report[key] for key in TIMING_KEYS}
    data["cpuFrame"] = {key: report["cpuFrame"][key] for key in CPU_KEYS}
    with (folder/"timing.csv").open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    actions = read(folder/"actions.json") if (folder/"actions.json").is_file() else []
    return dict(run=metadata(folder), report=data, live=read(folder/"runtime.json")["nprStudy"],
                rows=rows, actions=actions)


def validation(folder):
    file = folder/"validation.log"
    text = file.read_text(encoding="utf-8")
    check("VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in text and
          "Khronos Validation Layer Active" in text, "Inactive synchronization validation")
    errors, warnings = (text.count("Validation "+severity+":") for severity in ("Error", "Warning"))
    check(not errors and not warnings, "Validation found an error or warning")
    return dict(logSha256=sha(file), synchronization=True, errors=errors, warnings=warnings)


def launch(folder):
    study = read(folder/"runtime.json")["nprStudy"]
    report = read(folder/"timing.json")
    logs = [json.loads(line) for line in (folder/"launch.jsonl").read_text(encoding="utf-8").splitlines()]
    start = max(i for i, line in enumerate(logs) if line["message"]=="Opened scene: 01-portrait")
    logs = logs[start:]
    interface = next(line for line in logs if line["message"].startswith("Completed editor interface"))
    saved = next(line for line in logs if line["message"].startswith("Pipeline cache saved"))
    check(study["recordedFrames"]==180 and not study["frozen"] and study["scene"].endswith("01-portrait.azurelevel"),
          "Launcher did not reach idle portrait")
    return dict(frames=study["recordedFrames"], scene=study["scene"], gpu=report["gpu"],
                resolution=[study["width"],study["height"]], gpuFrame=study["gpuFrame"], editor=study["editor"],
                sceneToInterfaceMs=interface["timestamp_ms"]-logs[0]["timestamp_ms"],
                sceneLoad=report["sceneLoad"], pipelineCache=saved["message"],
                reportSha256=sha(folder/"runtime.json"), logSha256=sha(folder/"launch.jsonl"))


def traces(folder, bundle):
    capture, replay = read(folder/"capture.json"), read(folder/"replay.json")
    check(capture["status"] == replay["status"] == "passed" and capture["version"] == replay["version"],
          "Capture and replay result mismatch")
    check([x["frame"] for x in capture["captures"]] == [9, 19, 29], "Unexpected capture frames")
    items = {}
    for receipt, trace in zip(capture["captures"], replay["traces"], strict=True):
        check(receipt["file"]==trace["file"] and receipt["sha256"]==trace["sha256"], "RDC digest mismatch")
        for record in trace["beforeMaterials"]+trace["materials"]+trace["stages"]:
            for key in ("vertexSha256", "fragmentSha256"):
                if record.get(key):
                    items[record[key]] = sorted(name for name, digest in bundle["files"].items()
                                                  if digest==record[key] and name.endswith(".spv"))
    check(all(items.values()), "Replay contains a shader outside the editor snapshot")
    check(len(items) > 10, "Insufficient shader coverage")
    return dict(run=metadata(folder), captures=capture["captures"], replay=replay, programs=items)


def compact(summary):
    # Keep every switch in the compressed receipts. Summarize just the peaks here.
    report = {k: v for k,v in summary.items() if k not in ("pathChanges", "presentation", "over33ms")}
    changes = summary["pathChanges"]
    report["hostStallFrames"] = [s["frame"] for s in summary["over33ms"]]
    report["actions"] = len(changes)
    report["peakHostNearActionMs"] = max((max(x["window"]) for x in changes), default=None)
    if "presentation" in summary:
        present = summary["presentation"]
        short = {k: v for k,v in present.items() if not isinstance(v, list)}
        short["missingCount"] = len(present["missing"])
        short["unavailableCount"] = len(present["unavailable"])
        short["windowsWithMissingIntervals"] = sum(None in item["window"] for item in present["switchWindows"])
        short["peakAdjacentNearActionMs"] = max((ms for item in present["switchWindows"]
                                                 for ms in item["window"] if ms is not None), default=None)
        report["presentation"] = short
    return report


def verify_trace(record):
    replay = record["replay"]
    check([i["sha256"] for i in record["captures"]] == [t["sha256"] for t in replay["traces"]],
          "Unmatched capture receipts")
    summary = audit_trace(replay)
    modules = record["programs"]
    for trace, expected in zip(replay["traces"], ("npr_light", "npr_subpass", "npr_dynamic"), strict=True):
        for stage, name in zip(trace["stages"], (expected,"inner_outline","spatial_antialiasing"), strict=True):
            check("shaders/"+name+".frag.spv" in modules[stage["fragmentSha256"]], "Unexpected pass shader")
        names = [name for draw in trace["beforeMaterials"]
                 for name in modules.get(draw["fragmentSha256"],[])]
        for required in ("character_snapshot", "outline_mask", "shadow", "background"):
            check(any(name.startswith("shaders/"+required) for name in names), "Common pass absent: "+required)
    return summary


def pack(root, out):
    check(not out.exists(), "Choose a new output directory")
    out.mkdir(parents=True)
    identity = root/"verified/snapshot.json"
    snapshot = read(identity)
    bundle, editor = sha(identity), snapshot["files"]["AzureRender.exe"]
    inventory = dict(editorSha256=editor, bundleSha256=bundle, files=len(snapshot["files"]),
                     projectSha256=sha(PROJECT/"project.azureproject"), idleSha256=sha(PROJECT/"assets/idle.json"))
    for name in JOBS + IMAGES + ("trace", "validClock"):
        run = metadata(root/name)
        check(run["editorSha256"] == editor and run["bundleSha256"] == bundle, "Mixed editor versions: "+name)
        for key in ("studySha256", "settingsSha256", "inputsSha256"):
            check(inventory.setdefault(key,run[key])==run[key], "Project input changed: "+key)
        if name not in ("material3", "native3"):
            check(inventory.setdefault("levels",run["levels"])==run["levels"], "Scene files changed")
    checks = {}
    for name in JOBS:
        folder = root/name
        parts = timing(folder)
        result = timing_summary(**parts)
        check(result == audit_pace(folder), "Serialized timing changes the result")
        checks[name] = compact(result)
        item = dict(data=parts, summary=result, csvSha256=sha(folder/"timing.csv"))
        if (folder/"probe.json").is_file():
            item["wakeups"] = read(folder/"probe.json")
            item["diagnostic"] = read(folder/"stalls.json")
        save(out/(name+".json.gz"), item)
    trace = traces(root/"trace",snapshot)
    replay = verify_trace(trace)
    save(out/"vulkan.json.gz",trace)
    evidence = dict(imageInputs={name: metadata(root/name) for name in IMAGES},
                    images=audit_images(root/"images"), validationImages=audit_images(root/"valid"),
                    widgets=audit_ui(root/"ui"), matrix=audit_matrix(root/"matrix"),
                    nativeComparison=audit_material(root/"material3",root/"native3"),
                    validation=validation(root/"valid"), clockValidation=validation(root/"validClock"),
                    clockRun=metadata(root/"validClock"), launches=[launch(root/n) for n in ("open1","open2")])
    check(evidence["images"] == evidence["validationImages"], "Synchronization validation changed images")
    clock = read(root/"validClock/timing.json")
    evidence["clockValidation"]["present"] = presentation(clock["presentTiming"],clock["samples"],[])
    evidence["ctest"] = re.findall(r"Test\s+#\d+:\s+([\w.]+)\s+[.]+\s+Passed",
                                   (root/"ctest5.log").read_text(encoding="utf-8"))
    check(len(evidence["ctest"])==26, "Check CTest output")
    save(out/"visuals.json", evidence)
    save(out/"review.json", dict(schemaVersion=1, kind="editor-rehearsal", identity=inventory,
                                 timing=checks, vulkan=replay, files={p.name:sha(p) for p in sorted(out.iterdir())}))


def verify(out):
    report = read(out/"review.json")
    check(report["schemaVersion"]==1 and report["kind"]=="editor-rehearsal", "Unsupported evidence")
    check(set(report["files"]) == {"vulkan.json.gz", "visuals.json"} | {n+".json.gz" for n in JOBS},
          "Missing or extra artifact")
    for name, digest in report["files"].items():
        check(sha(out/name)==digest, "Corrupt archive: "+name)
    for name in JOBS:
        item = unpack(out/(name+".json.gz"))
        summary = timing_summary(**item["data"])
        check(item["summary"]==summary and compact(summary)==report["timing"][name], "Timing drift: "+name)
        run = item["data"]["run"]
        for k in ("bundleSha256", "editorSha256", "levels", "inputsSha256", "settingsSha256", "studySha256"):
            check(report["identity"][k]==run[k], "Run fingerprint mismatch: "+k)
    check(json.loads(json.dumps(verify_trace(unpack(out/"vulkan.json.gz")))) == report["vulkan"], "Vulkan receipt drift")
    visual = read(out/"visuals.json")
    check(visual["images"]==visual["validationImages"] and not any(visual["images"]["pathMismatches"]),
          "Validation image mismatch")
    check(len(visual["matrix"]["cases"])==12 and all(not any(i["crossPathMismatches"]+i["driftMismatches"])
          for i in visual["matrix"]["cases"]), "Missing or divergent view")
    check(len(visual["nativeComparison"]["comparison"])==3 and
          all(i["actualSha256"]==i["referenceSha256"] and not i["mismatchedPixels"]
              for i in visual["nativeComparison"]["comparison"]), "Native material mismatch")
    for v in ("validation", "clockValidation"):
        check(visual[v]["synchronization"] and not (visual[v]["warnings"] or visual[v]["errors"]),
              "Validation failed")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--from-run", type=Path, help="Create a fresh frozen receipt, then verify")
    args = parser.parse_args()
    if args.from_run:
        pack(args.from_run, args.directory)
    result = verify(args.directory)
    print("Verified", len(result["timing"]), "timing sessions,", len(result["vulkan"]["paths"]), "Vulkan paths")
