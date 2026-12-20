"""Locate long host intervals inside archived frame records. Diagnostic only, no exclusion."""
import argparse
from collections import Counter
import hashlib
from itertools import accumulate
from math import isfinite
from pathlib import Path
import re
from statistics import median

from audit import check, read, timing_summary
from evidence import HERE, save, sha, timing, unpack
from fixed_results import table
from fixed_shot import REVIEW, WORKLOAD
from limits import LIMITS
from run import preview, scene
from switch_results import NAMES, verify as verify_switches


def partition(data):
    """Match intervals by submitted frame. The timing residual includes the loop boundary."""
    report = data["report"]
    rows = data["rows"]
    cpu = report["cpuFrame"]
    host = report["framePacing"]
    n = report["samples"]
    columns = ["levelPoll","levelSnapshot","sceneFrame","rendererUpdate","recordCommands","other"]
    check(cpu["workStageColumns"]==columns and cpu["sampleOffsetFrame"]==0 and
          n==len(rows)==cpu["completedFrames"] and host["presentReturnFrames"]==list(range(2,n+1)),
          "Disjoint CPU and host histories")
    for key in ("totalSamplesMs","waitSamplesMs","workSamplesMs","workStagesMs"):
        check(len(cpu[key])==n,"CPU timeline incomplete")
    frames = []
    for frame,ms in zip(host["presentReturnFrames"],host["presentReturnIntervalsMs"],strict=True):
        i = frame-1
        total,wait,work,stages = [cpu[key][i] for key in ("totalSamplesMs","waitSamplesMs","workSamplesMs","workStagesMs")]
        check(frame==int(rows[i]["frame"]) and len(stages)==6 and isfinite(ms) and ms>0 and
              0<=wait<=total and abs(work+wait-total)<.00001 and abs(sum(stages)-work)<.00001,
              "Bad CPU accounting")
        if ms<=1000/30:
            continue
        nearest = min((abs(frame-action["frame"]) for action in data["actions"]),default=None)
        portions = dict(zip(columns,stages,strict=True),wait=wait,residual=ms-total)
        large = max(portions,key=portions.get)
        frames.append(dict(frame=frame,hostMs=ms,gpuMs=float(rows[i]["frameMs"]),path=rows[i]["renderPath"],
                           nearestAction=nearest,largest=large,**portions))
    return frames


def describe(spikes):
    if not spikes:
        return dict(count=0)
    return dict(count=len(spikes),largest=dict(Counter(r["largest"] for r in spikes)),
                gpuMedianMs=median(r["gpuMs"] for r in spikes),gpuMaxMs=max(r["gpuMs"] for r in spikes),
                maxHostMs=max(r["hostMs"] for r in spikes),
                gpuOver33=sum(r["gpuMs"]>1000/30 for r in spikes))

SWITCHES = HERE.parents[1]/"evidence/2026-12-20-npr-switches"
CASES = ["probe-1","probe-2"]+[f"limit-{i}" for i in range(1,5)]
MARKER = r"\[(\d+)\]\[info\]\[editor\].*Compatible document reused material pipelines"


def align(data,queue,markers):
    """Bound present-return wall times using in-frame scene markers, never the Vulkan clock."""
    report = data["report"]
    host = report["framePacing"]["presentReturnIntervalsMs"]
    elapsed = list(accumulate([0,0]+host))
    changes = [a["frame"] for a in data["actions"] if a["operation"]=="document.open"]
    check(len(changes)==len(markers)==18 and markers==sorted(set(markers)),"Scene markers missing")
    # Each marker must fall between the prior and current present return.
    left = max(stamp-elapsed[i] for stamp,i in zip(markers,changes,strict=True))
    right = min(stamp+1-elapsed[i-1] for stamp,i in zip(markers,changes,strict=True))
    check(left<=right,"Inconsistent scene log and interval histories")
    base = queue["anchor"][1]-queue["anchor"][0]
    drift = (queue["end"][1]-queue["end"][0]-base)/1e6
    check(queue["exitCode"]==0 and abs(drift)<2 and queue["counts"]>0,"Probe clocks or status")
    times = []
    previous = queue["anchor"][0]
    for a,b,d,e in queue["spans"]:
        check(previous<=a<=b<=d<=e<=queue["end"][0],"Overlapping probes")
        previous = e
        if b-a<30_000_000:
            continue
        start,end = (a+base)/1e6,(b+base)/1e6
        overlap = []
        for i,ms in enumerate(host,2):
            if ms<=1000/30:
                continue
            # For all admissible offsets, including a further 2 ms margin in both directions.
            span = min(end,left+elapsed[i]-2)-max(start,right+elapsed[i-1]+2)
            if span>0:
                overlap.append(dict(frame=i,minimumMs=round(span,3)))
        times.append(dict(durationMs=(b-a)/1e6,beforeLaunch=b<queue.get("launch",queue["anchor"])[0],
                          overlappingHostStalls=overlap))
    return dict(boundWidthMs=round(right-left,3),driftMs=drift,iterations=queue["counts"],peek=times,
                longRect=sum(d-b>=30_000_000 for a,b,d,e in queue["spans"]),
                longSleep=sum(e-d>=30_000_000 for a,b,d,e in queue["spans"]))


def schedule():
    actions = []
    for offset in range(0,6480,1080):
        actions += [scene(offset+180,1),scene(offset+360,2),preview(offset+540,path=1),
                    preview(offset+720,path=2),preview(offset+900,path=0),scene(offset+1080,0)]
    return actions


def review(record,case,identity):
    data = record["data"]
    run,report = data["run"],data["report"]
    rate = 120 if case.startswith("probe-") else LIMITS[int(case[-1])-1]
    check(record["case"]==case and data["actions"]==schedule(),"Unexpected operations")
    check(run["visible"] and not run["uiErrors"] and run["exitCode"]==0 and
          all(run[key]==identity[key] for key in ("inputsSha256","studySha256","editorSha256",
                                                  "settingsSha256","bundleSha256")), "Editor mismatch")
    check(report["samples"]==7200 and all(report[k]==v for k,v in WORKLOAD.items() if k not in ("width","height"))
          and (report["width"],report["height"])==(1600,900) and not report["gpuPassTimings"] and
          report["gpu"]=="NVIDIA GeForce RTX 4060 Laptop GPU","Unexpected display run")
    check(hashlib.sha256(table(data["rows"]).encode()).hexdigest()==run["rawSha256"]["timing.csv"],
          "GPU timing CSV mismatch")
    summary = timing_summary(**data)
    p = summary["presentation"]
    check(summary["maxRate"]==rate and summary["vsync"] and summary["presentMode"]=="FIFO" and
          p["stage"]=="first-pixel-out" and not p["changedDomain"] and not p["nonIncreasing"] and
          summary["lightingDraws"]==[5040,1080,1080], "Rate, mode or stage")
    spikes = partition(data)
    windows = summary["pathChanges"]
    result = dict(started=run["startedUtc"],limit=rate,observed=p["observed"],adjacent=p["adjacent"],
                  slots=p["complete"],zeros=len(p["unavailable"]),missing=len(p["missing"]),
                  gaps=len(p["gapsBetweenObservations"]),gpu=summary["gpuFrame"],host=summary["allPresentReturns"],
                  actionPeakHostMs=max(max(item["window"]) for item in windows),
                  actionPeakAdjacentMs=max(v for w in p["switchWindows"] for v in w["window"] if v is not None),
                  incompleteWindows=sum(None in w["window"] for w in p["switchWindows"]),
                  stalls=describe(spikes))
    if case.startswith("probe-"):
        result["probe"] = align(data,record["queue"],record["markers"])
    else:
        check("queue" not in record,"Extra queue probe during frame limit test")
    return result


def lower_limit(results):
    decisions = []
    for initial,candidate in (("limit-1","limit-2"),("limit-4","limit-3")):
        before,after = (results[k]["observed"] for k in (initial,candidate))
        decisions.append(dict(candidate=candidate,reference=initial,rate=after["rateHz"]>=60,
                              p95=after["p95Ms"]<=16.8,p99=after["p99Ms"]<before["p99Ms"],
                              stalls=after["over33_33ms"]<=before["over33_33ms"]))
    passed = all(d[key] for key in ("rate","p95","p99","stalls") for d in decisions)
    return dict(pairs=decisions,selected=80 if passed else 120)


def collect(root):
    verify_switches(SWITCHES)
    hidden = [row for name in NAMES for row in partition(unpack(SWITCHES/name))]
    records = {}
    identity = read(REVIEW)["identity"]
    for case in CASES:
        path = root/(case+".json.gz")
        records[case] = review(unpack(path),case,identity)
        records[case]["sha256"] = sha(path)
    dates = [v["started"] for v in records.values()]
    check(dates==sorted(set(dates)),"Launch order")
    return dict(hidden=describe(hidden),windows=records,decision=lower_limit(records))


def export(root,source):
    check(not (root/"results.json").exists() and not any(root.glob("*.json.gz")),"Use a new destination")
    identity = read(REVIEW)["identity"]
    for case in CASES:
        folder = source/case
        record = dict(case=case,data=timing(folder))
        record["data"]["run"]["rawSha256"]["timing.csv"] = sha(folder/"timing.csv")
        if case.startswith("probe-"):
            stamps = re.findall(MARKER,(folder/"editor.log").read_text(encoding="utf8",errors="replace"))
            record.update(queue=read(folder/"queue.json"),markers=list(map(int,stamps)),
                          logSha256=sha(folder/"editor.log"),queueSha256=sha(folder/"queue.json"))
        review(record,case,identity)
        save(root/(case+".json.gz"),record)
    save(root/"results.json",collect(root))


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root",type=Path)
    parser.add_argument("--export-from",type=Path)
    args = parser.parse_args()
    if args.export_from:
        export(args.root,args.export_from)
    report = collect(args.root)
    check(read(args.root/"results.json")==report,"Results changed")
    print("Host intervals verified",report["hidden"])
    for case,row in report["windows"].items():
        print(case,row["observed"],row["zeros"])
    print(report["decision"])
