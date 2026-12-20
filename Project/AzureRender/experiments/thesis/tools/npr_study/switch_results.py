"""Replay the predeclared six-launch design from raw switch records, without a GPU."""
import argparse
from datetime import datetime
import hashlib
import json
import math
from pathlib import Path
from statistics import fmean, median

from audit import check, read
from evidence import sha, unpack
from fixed_results import table
from switch_trial import FIXED, KEEP, PAIRS, PERIOD, SKIP, SYMBOLS, TOTAL, WARMUP, design, validate

PLAN = "713947f8e17588aa769ddb44c46907eed63028fbc89c61ddc96fd3a0509ba82e"
METRICS = ("localGpuMs", "frameGpuMs", "cpuUs")
NAMES = [f"switch-{n:02}.json.gz" for n in range(1,7)]


def segments(data, number, spec):
    check(data["planSha256"]==PLAN and data["run"]["kind"]==spec["purpose"], "Wrong switch study")
    validate(data,number,spec)
    local, whole = data["live"]["retired"], data["rows"]
    check(hashlib.sha256(table(whole).encode()).hexdigest()==data["run"]["rawSha256"]["timing.csv"],
          "CSV checksum")
    check(all(s["gpuMs"] and s["gpuMs"]>0 and s["recordingMs"]>0 and
              math.isfinite(s["gpuMs"]+s["recordingMs"]) for s in local), "Incomplete local timings")
    check(all(abs(sum(float(x[k]) for k in ("shadowMs","sceneMs","postProcessMs"))-
                  float(x["frameMs"]))<.00001 for x in whole), "Inconsistent whole-frame times")
    pacing = data["report"]["framePacing"]
    host = dict(zip(pacing["presentReturnFrames"],pacing["presentReturnIntervalsMs"],strict=True))
    check(all(math.isfinite(x) and x>0 for x in host.values()), "Invalid present return interval")
    rows = []
    for i,symbol in enumerate("".join(spec["launches"][number-1])):
        head = WARMUP+PERIOD*i  # 0-based slice. The command serial is head+1.
        window = range(head-1,head+6)
        peak = max(window,key=host.get)
        span = slice(head+SKIP,head+PERIOD)
        kept = local[span]
        check(len(kept)==KEEP and kept[0]["serial"]==head+SKIP+1 and kept[-1]["serial"]==head+PERIOD
              and all(SYMBOLS[s["path"]]==symbol for s in kept), "Segment bounds")
        previous = SYMBOLS[local[head-1]["path"]]
        rows.append(dict(launch=number,group=1+i//4,sequence=spec["launches"][number-1][i//4],
                         period=i%4+1,command=head+1,first=kept[0]["serial"],last=kept[-1]["serial"],
                         previous=previous,path=symbol,changed=previous!=symbol,hostPeakMs=host[peak],peakFrame=peak,
                         localGpuMs=fmean(s["gpuMs"] for s in kept),
                         frameGpuMs=fmean(float(x["frameMs"]) for x in whole[span]),
                         cpuUs=fmean(s["recordingMs"]*1000 for s in kept)))
    return rows


def compare(number, rows):
    schedule = design()[number-1]
    check(len(rows)==24 and all(
        (r["launch"],r["group"],r["sequence"],r["period"],r["path"])==
        (number,1+i//4,schedule[i//4],1+i%4,schedule[i//4][i%4]) for i,r in enumerate(rows)), "Period order")
    groups = {label:rows[i*4:i*4+4] for i,label in enumerate(schedule)}
    values = []
    for x,y in PAIRS:
        labels = (x+y+y+x,y+x+x+y)
        pair = dict(launch=number,contrast=f"{x}/{y}",ABBA=labels[0],BAAB=labels[1])
        for name in METRICS:
            numerator,denominator = [],[]
            for order,label in zip(("ABBA","BAAB"),labels,strict=True):
                group = groups[label]
                u,v = (fmean(r[name] for r in group if r["path"]==p) for p in (x,y))
                numerator.append(u)
                denominator.append(v)
                pair[f"{name}_{order}Delta"] = u-v
                pair[f"{name}_{order}Percent"] = 100*(u/v-1)
                pair[f"{name}_{order}Repeat"] = group[2][name]-group[1][name]
            a,b = fmean(numerator),fmean(denominator)
            pair[name+"_numerator"] = a
            pair[name+"_denominator"] = b
            pair[name+"_delta"] = a-b
            pair[name+"_percent"] = 100*(a/b-1)
        values.append(pair)
    return values


def distribution(series):
    return dict(n=len(series),low=min(series),high=max(series),median=median(series),
                lower=sum(v<0 for v in series),higher=sum(v>0 for v in series),
                medianAbs=median(map(abs,series)))


def summarize(rows,pairs):
    check(len(rows)==144 and len(pairs)==18, "Require all launches")
    contrasts, repeats, windows = {}, {}, {}
    for x,y in PAIRS:
        key = f"{x}/{y}"
        group = [r for r in pairs if r["contrast"]==key]
        check([r["launch"] for r in group]==list(range(1,7)), "Missing pair")
        contrasts[key] = {name:{col:distribution([r[name+"_"+col] for r in group])
                                for col in ("delta","percent","ABBADelta","BAABDelta")} for name in METRICS}
    for name in METRICS:
        repeats[name] = distribution([r[name+"_"+order+"Repeat"] for r in pairs for order in ("ABBA","BAAB")])
    for label in ("changed","unchanged"):
        peaks = [r["hostPeakMs"] for r in rows if r["changed"]==(label=="changed")]
        windows[label] = dict(n=len(peaks),median=median(peaks),peak=max(peaks),
                              over60Hz=sum(v>1000/60 for v in peaks),over30Hz=sum(v>1000/30 for v in peaks))
    return dict(kind="within-process-pilot",planSha256=PLAN,submittedFrames=6*TOTAL,measuredFrames=len(rows)*KEEP,
                contrasts=contrasts,repeatDifferences=repeats,hostWindowPeaksMs=windows)


def collect(root,files):
    spec = read(root/"plan.json")
    check(sha(root/"plan.json")==PLAN and spec["fixedPlanSha256"]==sha(FIXED/"plan.json") and
          spec["previousResultsSha256"]==sha(FIXED/"results.json"),"Plan or prior study has changed")
    rows,pairs,launches = [],[],[]
    previous = None
    for number,file in enumerate(files,1):
        data = unpack(file)
        start,issued,end = [datetime.fromisoformat(s) for s in
                            (data["before"]["utc"],data["run"]["startedUtc"],data["after"]["utc"])]
        check((previous is None or previous<start) and start<=issued<end,"Launch order")
        previous = end
        periods = segments(data,number,spec)
        rows.extend(periods)
        pairs.extend(compare(number,periods))
        launches.append(dict(launch=number,file=NAMES[number-1],sha256=sha(file),
                             before=data["before"],after=data["after"],wallSeconds=data["run"]["wallSeconds"]))
    report = summarize(rows,pairs)
    report.update(launches=launches)
    return report,table(rows),table(pairs)


def export(root,source):
    files = [source/name.split(".")[0]/"switch.json.gz" for name in NAMES]
    check(not any((root/name).exists() for name in NAMES+["results.json","segments.csv","pairs.csv"]),
          "Archive already exists")
    report,rows,pairs = collect(root,files)
    for file,launch in zip(files,report["launches"],strict=True):
        data = unpack(file)
        check(all(sha(file.parent/key)==digest for key,digest in data["run"]["rawSha256"].items()) and
              read(file.parent/"runtime.json")["nprStudy"]==data["live"] and
              all(read(file.parent/(side+".json"))==data[side] for side in ("before","after")),
              "Source record changed")
        blob = file.read_bytes()
        check(hashlib.sha256(blob).hexdigest()==launch["sha256"], "Switch file changed during export")
        with (root/launch["file"]).open("xb") as stream:
            stream.write(blob)
    for name,text in (("segments.csv",rows),("pairs.csv",pairs),
                      ("results.json",json.dumps(report,allow_nan=False,indent=2)+"\n")):
        with (root/name).open("x",encoding="utf8",newline="\n") as stream:
            stream.write(text)


def verify(root):
    check(sorted(f.name for f in root.glob("switch-*.json.gz"))==NAMES,"Unexpected switch files")
    report,rows,pairs = collect(root,[root/name for name in NAMES])
    check(read(root/"results.json")==report and (root/"segments.csv").read_text(encoding="utf8")==rows and
          (root/"pairs.csv").read_text(encoding="utf8")==pairs, "Archived summaries differ")
    return report


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("--export-from",type=Path)
    args = parser.parse_args()
    if args.export_from:
        export(args.archive,args.export_from)
    result = verify(args.archive)
    print(result["kind"],len(result["launches"]),"launches",result["measuredFrames"],"measured frames")
    for key,metrics in result["contrasts"].items():
        print(key,{k:round(v["delta"]["median"],6) for k,v in metrics.items()})
