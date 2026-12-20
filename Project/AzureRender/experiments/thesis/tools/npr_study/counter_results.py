"""Match replay counter samples to captured event IDs. Never infer missing memory counters."""
import argparse
from pathlib import Path

from audit import check, read
from evidence import save, sha, unpack

PIPELINE = ("IAPrimitives","VSInvocations","PSInvocations","CSInvocations","SamplesPassed")
DRAM = ("dram__bytes_read.sum","dram__bytes_write.sum")
PATHS = ("traditional","subpasses","dynamic")
SHOTS = ("preceding","main","lighting","outline","aa","compute","editor")


def reduce_file(file):
    source = read(file)
    check(source["status"]=="passed", "Replay failed")
    result = dict(version=source["version"], sourceSha256=sha(file),
                  nvperfSha256=source.get("nvperfSha256"), traces=[])
    for record in source["traces"]:
        descriptors = record["available"]
        selected = record["selected"]
        subset = {k:v for k,v in descriptors.items() if k in selected or v["name"].startswith("ERROR")}
        result["traces"].append(dict(file=record["file"],sha256=record["sha256"],
            values=record["values"],returned=record.get("counts"), selected=selected, descriptors=subset,
            enumerated=len(descriptors), debugMessageCount=len(record["messages"])))
    return result


def collect(root, folders, matrix, replay):
    data = []
    for folder in folders:
        record = reduce_file(folder/"counters.json")
        if record["nvperfSha256"]:
            check(sha(folder/"plugins/nv/nvperf_grfx_host.dll")==record["nvperfSha256"],"SDK identity")
        data.append(record)
    capture = matrix/"frames/capture_manifest.json"
    manifest = read(capture)
    trial = read(matrix/"run.json")
    identity = {k:trial[k] for k in ("editorSha256","bundleSha256","levels","inputsSha256")}
    audit = dict(schemaVersion=1, identity=identity, captureManifestSha256=sha(capture),
                 formats=manifest["sceneAttachmentFormats"],samples=manifest["rasterizationSamples"],
                 replaySha256=sha(replay), attempts=data)
    report = validate(audit,replay)
    save(root/"counters.json.gz",audit)
    report["recordSha256"] = sha(root/"counters.json.gz")
    save(root/"summary.json",report)


def group_samples(source, trace):
    check(source["sha256"]==trace["sha256"] and source["file"]==trace["file"],"Different capture")
    check(source["debugMessageCount"]==0,"Check replay messages")
    selected = source["selected"]
    check(set(PIPELINE)<=set(selected.values()),"Missing requested pipeline counters")
    for key,label in selected.items():
        desc = source["descriptors"][key]
        if label in PIPELINE:
            check(desc["unit"]=="CounterUnit.Absolute" and desc["type"]=="CompType.UInt", "Counter metadata")
        else:
            check(label in DRAM and desc["name"]==label and desc["unit"]=="CounterUnit.Bytes","DRAM metadata")
    groups = dict(preceding=[r["event"] for r in trace["beforeMaterials"]],
                  main=[r["event"] for r in trace["materials"]],
                  compute=[e for e,name in trace["operations"] if name=="vkCmdDispatch"])
    for name,stage in zip(("lighting","outline","aa"),trace["stages"],strict=True):
        groups[name]=[stage["event"]]
    draws = {row[0] for row in trace["draws"]}
    values = {int(k):v for k,v in source["values"].items()}
    check(len(values)==len(source["values"]), "Duplicate event ID")
    check(len(draws)==121 and len(groups["compute"])==2 and set(values)==draws|set(groups["compute"]),
          "Event set mismatch")
    known = [i for ids in groups.values() for i in ids]
    check(len(set(known))==len(known) and set(known)<=values.keys(),"Unmatched stage")
    groups["editor"] = sorted(draws-set(known))
    result = {}
    for k in SHOTS:
        ids = groups[k]
        row = dict(events=len(ids))
        for label in PIPELINE:
            samples = [values[i].get(label) for i in ids]
            check(all(isinstance(v,int) and 0<=v<2**63 for v in samples),"Invalid pipeline sample")
            row[label] = sum(samples)
        result[k] = row
    check(result["main"]["events"]==12 and result["preceding"]["events"]==96,"Draw partition")
    byte_counts = {key:sum(key in event for event in values.values()) for key in DRAM}
    if source["returned"] is not None:
        check(source["returned"].get("dram",0)==sum(byte_counts.values()) and
              source["returned"]["pipeline"]==len(PIPELINE)*len(values),"Counter result count")
    return dict(groups=result, byteSamples=byte_counts)


def validate(audit, replay):
    check(sha(replay)==audit["replaySha256"],"Trace digest changed")
    record = unpack(replay)
    check(all(record["run"][k]==v for k,v in audit["identity"].items()),"Matrix identity")
    check(audit["formats"]==[97,126,37] and audit["samples"]==1,"Matrix attachment metadata")
    out = []
    for attempt in audit["attempts"]:
        check(attempt["version"]==record["replay"]["version"], "Replay version mismatch")
        paths = {}
        for key,source,trace in zip(PATHS,attempt["traces"],record["replay"]["traces"],strict=True):
            paths[key] = group_samples(source,trace)
        out.append(paths)
    equal = {}
    for phase in SHOTS:
        first = out[0]["traditional"]["groups"][phase]
        equal[phase] = all(p["groups"][phase]==first for x in out for p in x.values())
    return dict(attempts=out, equalAcrossReplays=equal, materialColorBytes=8,normalBytes=4,
                fullStoreAndReadBpp=2*(8+4), idealLocalBpp=4, deltaMiB=(24-4)*1920*1080/1048576)


def verify(root, replay):
    record = root/"counters.json.gz"
    report = validate(unpack(record),replay)
    report["recordSha256"] = sha(record)
    check(report==read(root/"summary.json"),"Counter summary drift")
    return report


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive",type=Path)
    parser.add_argument("--replay",type=Path,default=Path(__file__).resolve().parents[2]/
                        "evidence/2026-12-20-npr-editor/vulkan.json.gz")
    parser.add_argument("--attempts",type=Path,nargs="+")
    parser.add_argument("--matrix",type=Path)
    args = parser.parse_args()
    if args.attempts:
        if not args.matrix:
            parser.error("Supply the matching material matrix capture")
        args.archive.mkdir(exist_ok=False)
        collect(args.archive,args.attempts,args.matrix,args.replay)
    report = verify(args.archive,args.replay)
    print("Repeated matches",report["equalAcrossReplays"])
    print("DRAM records", [sum(sum(p["byteSamples"].values()) for p in r.values()) for r in report["attempts"]])
