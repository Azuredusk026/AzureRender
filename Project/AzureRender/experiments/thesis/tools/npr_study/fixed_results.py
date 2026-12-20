"""Rebuild fixed-shot tables from the archived frame records without a GPU or scene assets."""
import argparse
import csv
from datetime import datetime
import hashlib
import io
import json
import math
from pathlib import Path
from statistics import fmean, median, variance

from audit import check, read
from evidence import sha, unpack
from fixed_shot import START, SAMPLE, PATHS, orders, verify_trial, WORKLOAD, FRAMES

NAMES = dict(zip(PATHS,"TSD"))
RECORDS = ("localGpu", "frameGpu", "cpuRecording")
PAIRS = {"S/T":("S","T"),"D/T":("D","T"),"D/S":("D","S"),"T5/T1":("end","start")}


def metric(values):
    check(len(values)==SAMPLE and all(math.isfinite(v) and v>0 for v in values), "Invalid measured series")
    first, last = fmean(values[:200]), fmean(values[-200:])
    mean = fmean(values)
    var = variance(values)
    return dict(mean=mean, p95=sorted(values)[math.ceil(.95*len(values))-1], variance=var,
                cv=math.sqrt(var)/mean, first=first, last=last, driftPercent=100*(last/first-1))


def measure(trial, spec, plan):
    pos = trial["position"]
    index = spec["sequence"][pos-1]
    verify_trial(trial,plan,index)
    check(hashlib.sha256(table(trial["rows"]).encode()).hexdigest()==trial["run"]["rawSha256"]["timing.csv"],
          "Whole-frame CSV checksum")
    local = trial["live"]["retired"][START-1:START-1+SAMPLE]
    frame = trial["rows"][START-1:START-1+SAMPLE]
    check(all(x["serial"]==int(y["frame"]) and y["renderPath"]==PATHS[index] and
              abs(sum(float(y[k]) for k in ("shadowMs","sceneMs","postProcessMs"))-
                  float(y["frameMs"]))<.00001 for x,y in zip(local,frame,strict=True)), "Disjoint frame IDs or times")
    record = dict(block=spec["number"],cycle=spec["cycle"],position=pos,
                  role="reference" if pos in (1,5) else "comparison", path=NAMES[PATHS[index]],
                  startedUtc=trial["run"]["startedUtc"],wallSeconds=trial["run"]["wallSeconds"])
    for side in ("before","after"):
        for key in ("tempC","graphicsMHz","memoryMHz","watts","busyPercent"):
            record[side+"_"+key] = trial[side][key]
    for name, values in zip(RECORDS, ([x["gpuMs"] for x in local],[float(y["frameMs"]) for y in frame],
                                      [1000*x["recordingMs"] for x in local]),strict=True):
        for key,v in metric(values).items():
            record[name+"_"+key] = v
    return record


def contrast(runs):
    check([r["position"] for r in runs]==list(range(1,6)) and
          [runs[0]["path"],runs[4]["path"]]==["T","T"], "Missing reference")
    targets = {r["path"]:r for r in runs[1:4]}
    check(set(targets)==set("TSD"), "Incomplete comparison triplet")
    targets.update(start=runs[0],end=runs[4])
    rows = []
    for code,(a,b) in PAIRS.items():
        x,y = targets[a],targets[b]
        row = dict(block=x["block"],cycle=x["cycle"],order="".join(r["path"] for r in runs[1:4]),
                   contrast=code,numerator=x["position"],denominator=y["position"])
        for key in RECORDS:
            u,v = x[key+"_mean"],y[key+"_mean"]
            row[key+"_delta"] = u-v
            row[key+"_percent"] = 100*(u/v-1)
            row[key+"_lowerVariance"] = x[key+"_variance"]<y[key+"_variance"]
            row[key+"_lowerCv"] = x[key+"_cv"]<y[key+"_cv"]
            row[key+"_p95Delta"] = x[key+"_p95"]-y[key+"_p95"]
        rows.append(row)
    return rows


def distribution(values):
    check(len(values)==12, "All twelve blocks required")
    drop = [median(values[:i]+values[i+1:]) for i in range(12)]
    return dict(n=12, median=median(values), low=min(values), high=max(values), lower=sum(v<0 for v in values),
                higher=sum(v>0 for v in values), medianAbsolute=median(map(abs,values)),
                cycles=[median(values[:6]),median(values[6:])], leaveOneOut=[min(drop),max(drop)])


def summarize(runs, comparisons, plan):
    check(len(runs)==60 and len(comparisons)==48, "Partial run set")
    detail, paths = {}, {}
    for code in PAIRS:
        group = [r for r in comparisons if r["contrast"]==code]
        detail[code] = {}
        for name in RECORDS:
            detail[code][name] = dict(
                delta=distribution([r[name+"_delta"] for r in group]),
                percent=distribution([r[name+"_percent"] for r in group]),
                lowerVariance=sum(r[name+"_lowerVariance"] for r in group),
                lowerCv=sum(r[name+"_lowerCv"] for r in group),
                p95Delta=distribution([r[name+"_p95Delta"] for r in group]))
    for label in ("T","S","D","reference"):
        group = [r for r in runs if (r["role"]=="reference" if label=="reference" else
                 r["role"]=="comparison" and r["path"]==label)]
        paths[label] = {}
        for name in RECORDS:
            paths[label][name] = dict(n=len(group), medianMean=median(r[name+"_mean"] for r in group),
                medianP95=median(r[name+"_p95"] for r in group),
                largeDrift=sum(abs(r[name+"_driftPercent"])>plan["driftFlagPercent"] for r in group))
    def limits(key):
        values = [r[side+"_"+key] for r in runs for side in ("before","after")]
        return [min(values),max(values)]
    return dict(kind="exploratory-fixed-shot", units={"localGpu":"ms","frameGpu":"ms","cpuRecording":"us"},
                blocks=12, processes=60, comparisons=36, referenceRuns=24,
                measuredFrames=60*SAMPLE, frameBudgetScaleMs=plan["budgetFraction"]*1000/plan["targetHz"],
                times=[runs[0]["startedUtc"],runs[-1]["startedUtc"]], boundaryTempC=limits("tempC"),
                boundaryGraphicsMHz=limits("graphicsMHz"), byPath=paths, contrasts=detail)


def collect(files, plan_file):
    plan = read(plan_file)
    key = sha(plan_file)
    check(plan["purpose"]=="exploratory-fixed-shot" and plan["blocks"]==orders() and
          (plan["firstSample"],plan["samples"],plan["frames"])==(START,SAMPLE,FRAMES) and
          plan["workload"]==WORKLOAD and plan["referencePositions"]==[1,5] and plan["paths"]==PATHS and
          plan["driftFlagPercent"]==10 and plan["budgetFraction"]==.01 and plan["targetHz"]==60, "Protocol")
    rows, paired, digests, fingerprints = [], [], {}, set()
    previous = None
    for spec, file in zip(plan["blocks"],files,strict=True):
        block = unpack(file)
        check(block["spec"]==spec and block["planSha256"]==key, "Wrong block or plan")
        digests[f'block-{spec["number"]:02}.json.gz'] = sha(file)
        trials = block["trials"]
        check([t["position"] for t in trials]==list(range(1,6)), "Missing process")
        for trial in trials:
            stamps = [datetime.fromisoformat(t) for t in
                      (trial["before"]["utc"],trial["run"]["startedUtc"],trial["after"]["utc"])]
            check(stamps[0]<=stamps[1]<stamps[2] and (previous is None or previous<stamps[0]),
                  "Trial order or time overlap")
            previous = stamps[2]
            fingerprint = trial["run"]["rawSha256"]["timing.csv"]
            check(fingerprint not in fingerprints,"Repeated raw result")
            fingerprints.add(fingerprint)
            rows.append(measure(trial, spec, plan))
        paired.extend(contrast(rows[-5:]))
    report = summarize(rows,paired,plan)
    report.update(planSha256=key, files=digests)
    return report,rows,paired


def table(rows):
    stream = io.StringIO()
    writer = csv.DictWriter(stream,rows[0].keys(),lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows)
    return stream.getvalue()


def verify(root):
    files = sorted(root.glob("block-*.json.gz"))
    report, rows, paired = collect(files,root/"plan.json")
    check(report==read(root/"results.json"), "Summary or archived records differ")
    for name, data in [("runs",rows),("contrasts",paired)]:
        check(table(data)==(root/(name+".csv")).read_text(encoding="utf8"), "Table mismatch "+name)
    return report


def export(root,source):
    files = [source/f"block-{n:02}"/"block.json.gz" for n in range(1,13)]
    check(not list(root.glob("block-*.json.gz")) and not any((root/file).exists()
          for file in ("results.json","runs.csv","contrasts.csv")), "Choose unused destinations")
    report, rows, paired = collect(files,root/"plan.json")
    for name, file in zip(report["files"],files,strict=True):
        block = unpack(file)
        for trial in block["trials"]:
            folder = file.parent/f'p{trial["position"]}'
            fingerprints = trial["run"]["rawSha256"]
            check(all(sha(folder/key)==expected for key,expected in fingerprints.items()) and
                  read(folder/"runtime.json")["nprStudy"]==trial["live"],"Source report changed")
        blob = file.read_bytes()
        check(hashlib.sha256(blob).hexdigest()==report["files"][name],"Record changed during export")
        with (root/name).open("xb") as stream:
            stream.write(blob)
    for path,data in [("runs.csv",table(rows)), ("contrasts.csv",table(paired)),
                      ("results.json",json.dumps(report,allow_nan=False,indent=2)+"\n")]:
        with (root/path).open("x",encoding="utf8",newline="\n") as stream:
            stream.write(data)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("--export-from",type=Path)
    args = parser.parse_args()
    if args.export_from:
        export(args.archive,args.export_from)
    result = verify(args.archive)
    print(result["kind"],result["blocks"],"blocks",result["measuredFrames"],"frames")
    for label, group in result["contrasts"].items():
        print(label, {k:round(v["delta"]["median"],6) for k,v in group.items()})
