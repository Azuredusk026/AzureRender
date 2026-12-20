"""Offline replay of the CMD launcher and ImGui controls. No models or private images."""
import argparse
import csv
import hashlib
from pathlib import Path

from audit import PATHS, check, intervals, presentation, read, stats
from evidence import CPU_KEYS, TIMING_KEYS, save, sha, unpack
from fixed_results import table
from fixed_shot import REVIEW, WORKLOAD
from host_intervals import describe, partition
from launch_check import buttons

CASES = ("check-live","check-live-2","check-screen-2")


def record(folder):
    runtime = read(folder/"runtime.json")
    report = read(folder/"timing.json")
    ws = runtime["editorWorkspace"]
    raw = {key:sha(folder/key) for key in ("runtime.json","timing.json","timing.csv","widgets.json")}
    # First launch wrote the workspace after the original reader stopped.
    # Preserve the completed raw reports. Do not invent a successful launcher receipt.
    receipt = read(folder/"check.json") if (folder/"check.json").is_file() else None
    timing = {k:report[k] for k in TIMING_KEYS}
    timing["cpuFrame"] = {k:report["cpuFrame"][k] for k in CPU_KEYS}
    keys = ("camera","frame","dirty","playing","mouseDown")
    with (folder/"timing.csv").open(encoding="utf8",newline="") as source:
        rows = list(csv.DictReader(source))
    return dict(case=folder.name,receipt=receipt,raw=raw,actions=read(folder/"widgets.json"),
                history=[{k:x[k] for k in keys} for x in ws["history"]],dpi=ws["dpi"],dirty=ws["dirty"],
                errors=ws["uiErrors"]+runtime["presentationErrors"]+runtime["scriptErrors"],
                live=runtime["nprStudy"],rows=rows,report=timing)


def assess(data,case):
    return assess_replay(data,case,read(REVIEW)["identity"],case=="check-screen-2")


def assess_replay(data,case,identity,screen):
    report,live,rows = data["report"],data["live"],data["rows"]
    receipt = data["receipt"]
    check(data["case"]==case and data["actions"]==buttons(6),"Button sequence")
    if receipt is None:
        check(case=="check-live" and data["raw"]["runtime.json"]==
              "beb14b534682f2cb9dc52338533026c59dee2899bce81070183d64a37ea44cc2",
              "Unexpected missing launcher receipt")
    if receipt:
        check(receipt["mode"]==("screen" if screen else "live") and receipt["frames"]==7200 and
              receipt["identity"]==identity and receipt["rawSha256"]==data["raw"] and
              receipt["widgetSha256"]==data["raw"]["widgets.json"],"Launcher identity")
    check(not data["dirty"] and not data["errors"] and live["active"] and not live["frozen"] and
          live["scene"]=="assets:/01-portrait.azurelevel" and live["path"]==live["layer"]==0 and
          live["outline"] and live["clean"] and live["strength"]==1,"Editor state")
    check(report["samples"]==live["recordedFrames"]==7200 and (live["width"],live["height"])==(1920,1080)
          and report["gpu"]=="NVIDIA GeForce RTX 4060 Laptop GPU" and all(report[k]==v for k,v in WORKLOAD.items())
          and not report["gpuPassTimings"] and (report["presentTiming"] is not None)==screen,"Workload")
    check(hashlib.sha256(table(rows).encode()).hexdigest()==data["raw"]["timing.csv"] and
          [int(row["frame"]) for row in rows]==list(range(1,7201)),"GPU CSV")
    history = data["history"]
    check([x["frame"] for x in history]==list(range(1,7201)) and not any(x["dirty"] or x["playing"] for x in history),
          "Wrong editor history")
    presses = [x["frame"] for x in history if x["mouseDown"]]
    check(presses==[a["frame"]+1 for a in data["actions"]],"Click not seen")
    cameras = [history[i]["camera"] for i in (100,200,600)]
    check(len(set(tuple(c) for c in cameras))==3,"Expected three cameras")
    retired = live["retired"]
    check([x["serial"] for x in retired]==list(range(1,7199)),"Missing in-flight result")
    for i,row in enumerate(rows):
        f = i%1200+1
        camera = 0 if f<155 or f>=1150 else 1 if f<490 else 2
        check(history[i]["camera"]==cameras[camera],"Wrong scene camera")
        path = 0 if f<607 or f>=1122 else 1 if f<857 else 2
        check(row["renderPath"]==PATHS[path],"Wrong GPU path after click")
        if i<len(retired):
            entry = retired[i]
            check(entry["path"]==path and entry["gpuMs"] and entry["gpuMs"]>0 and
                  (entry["width"],entry["height"])==(1920,1080),"Local read label or timing")
    check(live["lightingDraws"]==[4110,1500,1590],"Lighting count")
    host = report["framePacing"]
    check(host["vsync"] and host["presentMode"]=="FIFO" and host["maximumRate"]==120,"Presentation mode")
    values = host["presentReturnIntervalsMs"]
    timings = dict(zip(host["presentReturnFrames"],values,strict=True))
    # Two frames after hover, matching the release. Each seven-frame window includes the down event.
    windows = [{"frame":a["frame"]+2,"target":a["target"]} for a in data["actions"]]
    def peak(w):
        return max(timings[i] for i in range(w["frame"]-2,w["frame"]+5))
    result = dict(cameraOrder=cameras,presses=len(presses),host=intervals(values),stalls=describe(partition(data)),
                  gpu=stats([float(row["frameMs"]) for row in rows]),lighting=live["lightingDraws"],
                  maximumClickMs=max(map(peak,windows)),
                  maximumPathMs=max(peak(w) for w in windows if w["target"].startswith("npr.path.")),
                  maximumSceneMs=max(peak(w) for w in windows if w["target"].startswith("npr.scene.")))
    if screen:
        p = presentation(report["presentTiming"],7200,windows)
        check(p["stage"]=="first-pixel-out" and not p["changedDomain"] and not p["nonIncreasing"],"Output clock")
        result["output"] = dict(observed=p["observed"],adjacent=p["adjacent"],zeroCount=len(p["unavailable"]),
                                missingCount=len(p["missing"]),gapCount=len(p["gapsBetweenObservations"]),
                                incompleteClicks=sum(None in w["window"] for w in p["switchWindows"]))
    return result


def audit(root,source=None):
    results = {}
    if source:
        check(not any((root/(name+".json.gz")).exists() for name in CASES) and not (root/"results.json").exists(),
              "Use a new destination")
    for name in CASES:
        path = root/(name+".json.gz")
        if source:
            data = record(source/name)
            assess(data,name)
            save(path,data)
        results[name] = dict(sha256=sha(path),**assess(unpack(path),name))
    if source:
        save(root/"results.json",results)
    check(read(root/"results.json")==results,"Recomputed launch results differ")
    return results


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("--export-from",type=Path)
    args = parser.parse_args()
    for key,entry in audit(args.archive,args.export_from).items():
        print(key,entry["presses"],"clicks",entry["lighting"],"host",entry["host"])
