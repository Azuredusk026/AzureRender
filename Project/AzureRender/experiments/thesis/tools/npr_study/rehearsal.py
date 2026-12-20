"""记录答辩入口的工程进程并发情况。保留所有复演，不按快慢选择数据。"""
import argparse
from datetime import datetime,timezone
from pathlib import Path
from threading import Event,Thread
from time import perf_counter
import math

from audit import check,read
from display_replay import ENTRY,evaluate,verify_plan
from evidence import HERE,PROJECT,save,sha,unpack
from launch_check import LIVE_EDITOR,editor_plan,run
from launch_results import record

CURSOR = HERE.parents[1]/"evidence/2026-12-20-npr-cursor"
TOOLS = ("ctest","cmake","cl","link","ninja","msbuild","glslc","glslangvalidator","dxc","qrenderdoc","renderdoccmd")
POLICY = dict(standard="windows-process-sampling-1",ms=100,limitMs=500,executables=[x+".exe" for x in TOOLS],
              prefix="azure",frames=7200,steps=list(ENTRY),primary="over33_33ms")


def plan():
    previous = read(CURSOR/"plan.json")
    verify_plan(previous)
    check(editor_plan(LIVE_EDITOR)["identity"]==previous["event"],"Different editor")
    return dict(policy=POLICY,createdUtc=datetime.now(timezone.utc).isoformat(),editor=previous["event"],
                launcher=sha(PROJECT/"OpenStudy.cmd"),sizing=sha(PROJECT/"study_window.py"),
                source={p:sha(HERE/p) for p in ("rehearsal.py","launch_check.py","launch_results.py","display_replay.py")})


def monitored(name):
    key = name.casefold()
    return key in POLICY["executables"] or key.startswith(POLICY["prefix"]) and key.endswith(".exe")


def sample():
    # Only matching process IDs leave this function. An inaccessible executable is never assumed to be our editor.
    import psutil
    target,others = [],[]
    for proc in psutil.process_iter(["name","pid"]):
        name = proc.info["name"] or ""
        if not monitored(name):
            continue
        if name.casefold()=="azurerender.exe":
            try:
                if Path(proc.exe())==LIVE_EDITOR:
                    target.append(proc.pid)
                    continue
            except (psutil.Error,OSError):
                pass
        others.append(proc.pid)
    return sorted(target),sorted(others)


def coverage(watch):
    rows = watch["rows"]
    check(len(rows)>2,"Missing process samples")
    stamps = [0.0]
    found,other = set(),set()
    active = []
    for i,(t,editor,matched) in enumerate(rows):
        check(math.isfinite(t) and t>=stamps[-1] and all(type(pid) is int and pid>0 for pid in editor+matched)
              and len(set(editor+matched))==len(editor+matched),"Invalid process sample")
        found.update(editor)
        other.update(matched)
        if editor:
            active.append(i)
        stamps.append(t)
    check(active and math.isfinite(watch["elapsedMs"]) and watch["elapsedMs"]>=stamps[-1],"No editor coverage")
    stamps.append(watch["elapsedMs"])
    gap = max(b-a for a,b in zip(stamps,stamps[1:]))
    contiguous = len(found)==1 and active==list(range(active[0],active[-1]+1))
    complete = (gap<=POLICY["limitMs"] and contiguous and len(active)>1 and
                0<active[0] and active[-1]<len(rows)-1)
    return dict(samples=len(rows),editorSamples=len(active),maxGapMs=gap,otherPids=len(other),
                overlap=sum(bool(e and group) for _,e,group in rows),
                complete=complete,isolated=complete and not other)


def collect(folder,frozen,mode):
    name = "launch-"+mode
    check(name in ENTRY and not folder.exists(),"Expected a fresh launch directory")
    current = plan()
    check(all(frozen[k]==v for k,v in current.items() if k!="createdUtc"),"Changed procedure")
    sample()
    stop = Event()
    start = perf_counter()
    rows,errors = [],[]

    def measure():
        editor,others = sample()
        rows.append([round((perf_counter()-start)*1000,3),editor,others])

    def watch():
        try:
            while not stop.wait(POLICY["ms"]/1000):
                measure()
        except Exception as exc:
            errors.append(exc)

    measure()
    monitor = Thread(target=watch)
    monitor.start()
    try:
        run(folder,mode)
    finally:
        stop.set()
        monitor.join()
        measure()
        if folder.is_dir():
            save(folder/"watch.json",dict(rows=rows,elapsedMs=round((perf_counter()-start)*1000,3)))
    if errors:
        raise errors[0]
    result = assess(dict(launch=record(folder),watch=read(folder/"watch.json")),frozen,name)
    print(name,result["monitor"],result["host"],result["maximumPathMs"])


def assess(item,frozen,name):
    check(frozen["policy"]==POLICY and name in ENTRY,"Unexpected procedure")
    data = item["launch"]
    receipt = data["receipt"]
    check(receipt["startedUtc"]>frozen["createdUtc"] and receipt["launcherSha256"]==frozen["launcher"]
          and receipt["identity"]==frozen["editor"] and receipt["displaySha256"]==frozen["sizing"],
          "Unexpected launcher or run date")
    summary = evaluate(read(CURSOR/"plan.json"),name,data)
    summary["monitor"] = coverage(item["watch"])
    check(item["watch"]["elapsedMs"]>=receipt["seconds"]*1000-100,"Monitor ended before launcher")
    return summary

def audit(archive,source=None):
    frozen = read(archive/"plan.json")
    check(frozen["policy"]==POLICY,"Different policy")
    if source:
        check(not (archive/"results.json").exists(),"Refuse replacement")
        folders = sorted(p for p in source.iterdir() if p.is_dir())
        for folder in folders:
            for name in ENTRY:
                path = folder/name
                item = dict(launch=record(path),watch=read(path/"watch.json"))
                assess(item,frozen,name)
                save(archive/(folder.name+"-"+name+".json.gz"),item)
    results = {}
    for path in sorted(archive.glob("*.json.gz")):
        label,sep,kind = path.name.removesuffix(".json.gz").rpartition("-launch-")
        name = "launch-"+kind
        check(sep and label and name in ENTRY,"Unknown archive")
        result = assess(unpack(path),frozen,name)
        results.setdefault(label,{})[name] = dict(sha256=sha(path),**result)
    check(results and all(set(group)==set(ENTRY) and group[ENTRY[0]]["startedUtc"]<group[ENTRY[1]]["startedUtc"]
                          for group in results.values()),"Missing or reversed rehearsals")
    output = archive/"results.json"
    if source:
        save(output,results)
    check(results==read(output),"Changed evidence")
    return results


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cmd = cli.add_subparsers(dest="command",required=True)
    cmd.add_parser("status")
    cmd.add_parser("freeze").add_argument("archive",type=Path)
    run_cli = cmd.add_parser("collect")
    run_cli.add_argument("archive",type=Path)
    run_cli.add_argument("batch",type=Path)
    run_cli.add_argument("mode",choices=["live","screen"])
    check_cli = cmd.add_parser("audit")
    check_cli.add_argument("archive",type=Path)
    check_cli.add_argument("--from-run",type=Path)
    args = cli.parse_args()
    if args.command=="status":
        editor,others = sample()
        print("Study",len(editor),"other editor, test or build processes",len(others))
        return int(bool(editor or others))
    if args.command=="freeze":
        args.archive.mkdir(parents=True,exist_ok=False)
        save(args.archive/"plan.json",plan())
    elif args.command=="collect":
        if args.mode=="screen":
            check((args.batch/ENTRY[0]/"watch.json").is_file(),"Collect ordinary timing first")
        collect(args.batch.resolve()/("launch-"+args.mode),read(args.archive/"plan.json"),args.mode)
    else:
        for label,pair in audit(args.archive,args.from_run).items():
            for name,data in pair.items():
                print(label,name,data["monitor"],data["host"])


if __name__=="__main__":
    raise SystemExit(main())
