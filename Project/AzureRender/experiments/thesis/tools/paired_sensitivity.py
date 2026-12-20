"""Recompute the descriptive checks on the two independent sphere archives."""
import argparse
import csv
import gzip
import json
import math
from pathlib import Path
from statistics import fmean, median
import subprocess
import zipfile

from archive_audit import HERE, PATHS, audit, describe, digest

ARCHIVE = HERE/"delivery/2026-12-13/DMT2309242_Evidence.zip"
PHONE = HERE/"evidence/2026-12-19-pixel7"
REVISION = "27e2554c3477b14f24f062d91c5f1269e77aa744"
CONDITIONS = [(w, h, mesh) for w,h in [(1920,1080), (2560,1440)] for mesh in ("low","high")]
PAIRS = {"S/T":(1,0), "D/T":(2,0), "D/S":(2,1)}
NAMES = {"pixel6":"Pixel 6", "pixel7":"Pixel 7", "rtx4060":"RTX 4060 Laptop"}


def check(valid, reason):
    if not valid:
        raise ValueError(reason)


def read(file):
    return json.loads(file.read_bytes())


def lf(data):
    return data.replace(b"\r\n", b"\n")


def source_identity(bundle, old):
    manifest = bundle.read("build-records/android-build.json")
    check(digest(manifest)==old["artifacts"]["androidBuildManifestSha256"], "Build record mismatch")
    record = json.loads(manifest)
    check(record["binarySha256"]==old["artifacts"]["binaries"]["pixel6"], "Wrong Pixel 6 file")
    results = {}
    for item, expected in record["sources"].items():
        name = item.replace("\\", "/")
        body = lf(bundle.read(name))
        check(digest(body)==expected, "Pixel 6 source mismatch "+name)
        # Read the immutable source reference listed in the replication notes.
        other = subprocess.check_output(["git","show", REVISION+":Project/AzureRender/"+name], cwd=HERE)
        results[name] = dict(pixel6=expected, pixel7=digest(lf(other)))
    return results


def mobile_conditions(report):
    later = read(PHONE/"plan.json")
    index = read(PHONE/"index.json")
    payload = {v:k for k,v in (line.split() for line in later["payload"].splitlines() if line.strip())}
    with zipfile.ZipFile(ARCHIVE) as bundle:
        original = json.loads(bundle.read("frozen/formal-index.json"))
        plan = bundle.read("frozen/formal-plan.json")
        check(original["planSha256"]==digest(plan), "Frozen plan fingerprint")
        older = json.loads(plan)
        sources = source_identity(bundle, older)
    check(later["settings"]==older["settings"], "Settings mismatch")
    schedules = {b["block"]:b for b in older["blocks"]}
    check(later["blocks"]==[dict(b,device="pixel7") for b in older["blocks"] if b["device"]=="pixel6"],
          "Replication order mismatch")
    android = older["devices"]["pixel6"]
    boundaries = []
    for row in original["accepted"]:
        b = schedules[row["block"]]
        check(row["device"]==b["device"] and row["path"]==b["paths"][row["position"]-1],
              "Position differs from original plan")
        if row["device"]=="pixel6":
            for point in (row["before"],row["after"]):
                check(point["thermalStatus"]==0 and point["supply"]==android["supply"], "Pixel 6 boundary")
                boundaries.append(point["batteryTemperatureC"])
    series, replica, drivers = {}, [], set()
    for block in index:
        if not block["accepted"]:
            continue
        num = block["block"]
        series[num] = {}
        for run in block["runs"]:
            for point in (run["before"],run["after"]):
                check(point["thermal"]==0 and point["power"]==later["power"], "Pixel 7 boundary")
                replica.append(point["temperature"]/10)
            data = json.loads(gzip.decompress((PHONE/run["raw"]).read_bytes()))
            drivers.add(data["driverVersion"])
            frames = data["gpuMs"]
            series[num][run["path"]] = [fmean(frames[i:i+50]) for i in range(0,1000,50)]
    for device, blocks in report["blocks"].items():
        for num, paths in blocks.items():
            b = schedules[num]
            check((device=="pixel7" and b["device"]=="pixel6" or device==b["device"]) and
                  list(paths)==b["paths"] and paths["traditional"]["condition"]==
                  [b["width"],b["height"],b["complexity"]], "Order or workload mismatch")
    shaders = older["artifacts"]["shaders"]
    check({k[8:]:v for k,v in payload.items() if k.startswith("shaders/")}==shaders, "SPIR-V mismatch")
    def env(values, power, driver, binary):
        return dict(boundaryCount=len(values), batteryC=[min(values),max(values)], power=power,
                    driver=driver, benchmarkSha256=binary)
    check(len(drivers)==1 and len(replica)==120 and len(boundaries)==84, "Missing boundary record")
    return dict(pixel6=env(boundaries,android["supply"],android["driverVersion"],older["artifacts"]["binaries"]["pixel6"]),
                pixel7=env(replica,later["power"],next(iter(drivers)),payload["benchmark"]),
                commonSpirv=shaders, pixel7SourceReference=REVISION, lfSources=sources,
                plans=[digest(plan),digest((PHONE/"plan.json").read_bytes())]), series


def delta(a,b):
    check(math.isfinite(a) and math.isfinite(b) and a>0 and b>0, "Timing unavailable")
    return 100*(a/b-1)


def pairs(blocks, comparison):
    num, den = (PATHS[i] for i in PAIRS[comparison])
    records = []
    for key, block in blocks.items():
        left, right = block[num], block[den]
        first, last = [delta(left[k],right[k]) for k in ("firstMs","lastMs")]
        records.append(dict(block=key, order="".join("TSD"[PATHS.index(k)] for k in block),
                            numeratorFirst=list(block).index(num)<list(block).index(den),
                            gpuPercent=delta(left["gpuMs"],right["gpuMs"]), gpuMs=left["gpuMs"]-right["gpuMs"],
                            firstPercent=first, lastPercent=last, signReversed=first*last<0,
                            cpuUs=left["cpuUs"]-right["cpuUs"], lowerVariance=left["varianceMs2"]<right["varianceMs2"],
                            lowerCv=left["cv"]<right["cv"]))
    return records


def describe_pairs(rows):
    values = [r["gpuPercent"] for r in rows]
    check(len(values)>=3, "Too few pairs")
    omitted = [median(values[:i]+values[i+1:]) for i in range(len(values))]
    def by_position(first):
        selected = [r["gpuPercent"] for r in rows if r["numeratorFirst"]==first]
        return dict(n=len(selected), median=median(selected) if selected else None)
    def mid(k):
        return median(r[k] for r in rows)
    return dict(n=len(rows), medianPercent=median(values), minimum=min(values), maximum=max(values),
                medianGpuMs=mid("gpuMs"), medianCpuUs=mid("cpuUs"),
                faster=sum(v<0 for v in values), lowerVariance=sum(r["lowerVariance"] for r in rows),
                lowerCv=sum(r["lowerCv"] for r in rows), signReversed=sum(r["signReversed"] for r in rows),
                firstPercent=mid("firstPercent"), lastPercent=mid("lastPercent"),
                leaveOneOut=[min(omitted),max(omitted)], earlier=by_position(True), later=by_position(False))


def groups(report):
    full = report["blocks"]
    for device in NAMES:
        yield device, full[device]
    yield "pixel7Matched", {k:full["pixel7"][k] for k in full["pixel6"]}


def results(report):
    summary, raw = {}, []
    for device, blocks in groups(report):
        def describe_group(g):
            return {code:describe_pairs(pairs(g, code)) for code in PAIRS}
        entries = []
        for w,h,mesh in CONDITIONS:
            group = {n:b for n,b in blocks.items() if b["traditional"]["condition"]==[w,h,mesh]}
            entries.append(dict(condition=[w,h,mesh],blocks=list(group),comparisons=describe_group(group)))
            if device in NAMES:
                for code in PAIRS:
                    raw.extend(dict(device=device,width=w,height=h,mesh=mesh,comparison=code,**item)
                               for item in pairs(group,code))
        summary[device] = dict(full=describe_group(blocks), byCondition=entries)
        known = describe(blocks)["comparisons"]
        for code, (i,j) in PAIRS.items():
            original = known[PATHS[i]+"/"+PATHS[j]]
            calculated = summary[device]["full"][code]
            check(calculated["medianPercent"]==original["medianPercent"] and
                  calculated["faster"]==original["fasterBlocks"], "Different aggregation")
    check(len(raw)==150, "A block or contrast is missing")
    return summary, raw


def main(out):
    from sphere_figures import condition_plot, series_plot
    report = audit(ARCHIVE,PHONE)
    compact = {k:v for k,v in report.items() if k!="blocks"}
    check(compact==read(HERE/"evidence/2026-12-20-review/summary.json"), "Baseline changed")
    mobile, series = mobile_conditions(report)
    summary, raw = results(report)
    out.mkdir(parents=True, exist_ok=False)
    data = dict(schemaVersion=1, kind="post-hoc-sphere", indexSha256=report["indexSha256"],
                conditions=mobile, summaries=summary)
    with (out/"pairs.csv").open("x", newline="", encoding="utf8") as stream:
        writer = csv.DictWriter(stream, list(raw[0]), lineterminator="\n")
        writer.writeheader()
        writer.writerows(raw)
    for name,doc in [("sensitivity",data),("pixel7-every50",series)]:
        (out/(name+".json")).write_text(json.dumps(doc, allow_nan=False,indent=2)+"\n",encoding="utf8",newline="\n")
    condition_plot(out, summary, NAMES)
    series_plot(out, summary["pixel7"]["byCondition"], series)
    print("Paired contrasts", len(raw), "Pixel 7 process series", len(series)*3)


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output", required=True, type=Path)
    main(parser.parse_args().output)
