"""Freeze and audit a Windows display-query A/B with the ordinary editor and UI controls."""
import argparse
from datetime import datetime, timezone
import hashlib
import json
from pathlib import Path

from audit import check, read
from evidence import HERE, save, sha, unpack
from fixed_shot import REVIEW, check_inputs
from launch_check import editor_plan, run
from launch_results import assess_replay, record

ORDER = ("poll-1","event-1","event-2","poll-2")
ENTRY = ("launch-live", "launch-screen")
TRIAL = "display-queries-1"


def shared_files(exe):
    files = read(exe.parent/"snapshot.json")["files"]
    check(files.pop("AzureRender.exe")==sha(exe),"Unknown executable")
    return hashlib.sha256(json.dumps(files,sort_keys=True).encode()).hexdigest()


def verify_plan(plan):
    check(plan["protocol"]==TRIAL and tuple(plan["order"])==ORDER and plan["frames"]==7200 and
          plan["presses"]==126 and plan["primary"]=="over33_33ms","Different procedure")
    a,b = plan["poll"],plan["event"]
    reference = read(REVIEW)["identity"]
    for identity in (a,b):
        check(set(identity)==set(reference) and all(identity[k]==reference[k] for k in reference
              if k not in ("editorSha256","bundleSha256","files")), "Different scene or setting")
    check(a["editorSha256"] != b["editorSha256"] and a["bundleSha256"] != b["bundleSha256"] and
          a["files"]==b["files"] and len(plan["resources"])==64, "Invalid editor pair")


def freeze(poll,event,path):
    plan = dict(protocol=TRIAL,order=ORDER,primary="over33_33ms",frames=7200,presses=126,
                createdUtc=datetime.now(timezone.utc).isoformat(),resources=shared_files(event),
                source={p:sha(HERE/p) for p in ("display_replay.py","launch_check.py","launch_results.py")})
    for key,exe in (("poll",poll),("event",event)):
        sample = editor_plan(exe)
        check_inputs(sample,exe)
        check(shared_files(exe)==plan["resources"],"Mismatched DLLs or shaders")
        plan[key] = sample["identity"]
    verify_plan(plan)
    save(path,plan)


def selected(plan,name):
    check(name in ORDER+ENTRY,"Unplanned trial")
    return plan["poll" if name.startswith("poll") else "event"]


def collect(path,exe,folder):
    plan,name = read(path),folder.name
    verify_plan(plan)
    check(name in ORDER and all(sha(HERE/f)==v for f,v in plan["source"].items()),"Unplanned run or tool change")
    check(editor_plan(exe)["identity"]==selected(plan,name) and shared_files(exe)==plan["resources"],
          "Incorrect editor or resources")
    check(all((folder.parent/p/"check.json").exists() for p in ORDER[:ORDER.index(name)]),"Order")
    run(folder,"live",exe)
    print(evaluate(plan,name,record(folder))["host"])


def evaluate(plan,name,data):
    identity = selected(plan,name)
    receipt = data["receipt"]
    check(receipt and receipt["entry"]==("direct" if name in ORDER else "launcher") and
          receipt["startedUtc"]>plan["createdUtc"] and receipt["cycles"]==6,"Invocation")
    if name in ORDER:
        check(receipt["window"]==[1920,1080] and receipt["scale"]==1.0,"Comparison dimensions")
    check(data["dpi"]==1.5,"Comparison scale")
    result = assess_replay(data,name,identity,name=="launch-screen")
    values = data["report"]["framePacing"]["presentReturnIntervalsMs"]
    check(len(values)==7199,"Dropped return interval")
    result["over100ms"] = sum(v>100 for v in values)
    result["excess33ms"] = sum(max(0,v-1000/30) for v in values)
    result["startedUtc"] = receipt["startedUtc"]
    return result


def audit(archive,source=None,include_launch=False):
    plan = read(archive/"plan.json")
    verify_plan(plan)
    results = {}
    phases = ORDER+ENTRY if include_launch else ORDER
    for name in phases:
        entry = archive/(name+".json.gz")
        if source and (name in ENTRY)==include_launch:
            data = record(source/name)
            evaluate(plan,name,data)
            save(entry,data)
        results[name] = dict(sha256=sha(entry),**evaluate(plan,name,unpack(entry)))
    clocks = [results[k]["startedUtc"] for k in ORDER]
    check(clocks==sorted(set(clocks)),"Out-of-order ABBA")
    check(all(item["cameraOrder"]==results[ORDER[0]]["cameraOrder"] for item in results.values()),"Camera drift")
    for names,path in ((ORDER,archive/"comparison.json"),(ENTRY,archive/"launch.json")):
        if names==ENTRY and not include_launch:
            continue
        expected = {key:results[key] for key in names}
        if source and (names==ENTRY)==include_launch:
            save(path,expected)
        check(read(path)==expected,"Results changed")
    return results


if __name__=="__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    commands = cli.add_subparsers(dest="mode",required=True)
    f = commands.add_parser("freeze")
    f.add_argument("plan",type=Path)
    f.add_argument("poll",type=Path)
    f.add_argument("event",type=Path)
    c = commands.add_parser("collect")
    c.add_argument("plan",type=Path)
    c.add_argument("exe",type=Path)
    c.add_argument("output",type=Path)
    a = commands.add_parser("audit")
    a.add_argument("archive",type=Path)
    a.add_argument("--export-from",type=Path)
    a.add_argument("--include-launch",action="store_true")
    args = cli.parse_args()
    if args.mode=="freeze":
        freeze(args.poll.resolve(strict=True),args.event.resolve(strict=True),args.plan)
    elif args.mode=="collect":
        collect(args.plan,args.exe.resolve(strict=True),args.output.resolve())
    else:
        for name,x in audit(args.archive,args.export_from,args.include_launch).items():
            print(name,x["host"],"over 100 ms",x["over100ms"])
