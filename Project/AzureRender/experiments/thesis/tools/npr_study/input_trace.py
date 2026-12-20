"""Replay slow Win32 input calls from local Release diagnostics. No graphics data required."""
import argparse
import hashlib
from pathlib import Path

from audit import check, intervals, read
from evidence import save, sha, unpack
from launch_check import buttons


# The two additional probe locations in diag6 also ran a second time in diag7.
BUILD = {"diag3":"diag2", "diag4":"diag4", "diag5":"diag5", "diag6":"diag6",
         "diag7":"diag6", "diag8":"diag8", "messages-1":"diag5", "messages-2":"diag8",
         "messages-3":"diag8", "messages-4":"diag5"}


def export(root,case,build_key=None):
    path = root/case
    build_key = build_key or BUILD[case]
    build = root/build_key
    frame = read(path/"timing.json")
    report = read(path/"runtime.json")
    host = frame["framePacing"]
    ws,live = report["editorWorkspace"],report["nprStudy"]
    check(frame["samples"]==live["recordedFrames"]==7200 and
          (frame["width"],frame["height"])==(1920,1080) and host["maximumRate"]==120 and
          host["vsync"] and host["presentMode"]=="FIFO" and frame["presentTiming"] is None,
          "Invalid display probe")
    check(not ws["uiErrors"] and not ws["dirty"] and not report["presentationErrors"] and
          host["presentReturnFrames"]==list(range(2,7201)), "Invalid window or frame sequence")
    files = ("timing.json","runtime.json","trace.csv","editor.log")
    return dict(build=build_key,executable=sha(build/"AzureRender.exe"),
                sources={x.name:sha(x) for x in sorted(build.glob("*.cpp"))},
                header=sha(build/"diag.hpp"),raw={f:sha(path/f) for f in files},
                intervals=host["presentReturnIntervalsMs"],trace=(path/"trace.csv").read_text(encoding="ascii"),
                clicks=[x["frame"] for x in ws["history"] if x["mouseDown"]],draws=live["lightingDraws"])


def review(item):
    check(item["clicks"]==[x["frame"]+1 for x in buttons(6)] and item["draws"]==[4110,1500,1590],
          "Wrong interactions")
    values = item["intervals"]
    check(len(values)==7199 and min(values)>0, "Incomplete interval history")
    check(hashlib.sha256(item["trace"].encode("ascii")).hexdigest()==item["raw"]["trace.csv"],
          "Changed diagnostic trace")
    calls = {}
    for line in item["trace"].splitlines():
        head,message,clock,ns = line.rsplit(",",3)
        frame,label = head.split(",",1)
        frame,ns = int(frame),int(ns)
        check(1<=frame<=7200 and int(message)>=0 and int(clock)>=ns>=7000000, "Invalid event")
        calls.setdefault(label,[]).append([frame,ns/1e6])
    return dict(host=intervals(values),
                longFrames=[i for i,x in enumerate(values,2) if x>1000/30],
                calls={name:dict(over7=len(entries),over100=[x for x in entries if x[1]>100])
                       for name,entries in sorted(calls.items())})


def audit(folder,source=None):
    log,results = folder/"input.json.gz",folder/"input-results.json"
    if source:
        data = {case:export(source,case) for case in BUILD}
        for item in data.values():
            review(item)
        save(log,data)
    data = unpack(log)
    check(set(data)==set(BUILD),"Missing cases")
    by_build,rows = {},{}
    for case,build in BUILD.items():
        item = data[case]
        check(item["build"]==build and by_build.setdefault(build,item["executable"])==item["executable"],
              "Mismatched probe")
        rows[case] = review(item)
    check(len(set(by_build.values()))==len(by_build),"Repeated probe executable")
    summary = dict(sha256=sha(log),rows=rows)
    if source:
        save(results,summary)
    check(read(results)==summary,"Changed statistics")
    return rows


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("--export-from",type=Path)
    args = parser.parse_args()
    for case,result in audit(args.archive,args.export_from).items():
        print(case,result["host"]["p95Ms"],result["longFrames"])
