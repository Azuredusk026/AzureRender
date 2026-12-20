"""发布版逐项核对。归档只保存报告、摘要与去除本机路径的运行参数。"""
import argparse
import json
from pathlib import Path
import re

from audit import (PATHS, audit_images, audit_material, audit_matrix, audit_ui, check, presentation, read)
import display_replay
import validation_deltas as controls
from evidence import IMAGES, PROJECT, metadata, save, sha, traces, unpack, validation, verify_trace
from fixed_shot import check_inputs
from launch_check import LIVE_EDITOR, editor_plan

FILES = ("vulkan.json.gz","earlier.json.gz","visuals.json.gz","checks.json","validation.json.gz")
SHOTS = {"Portrait":2,"Material-detail":6,"Material":8,"Normals":10,"Light-bands":12,"Depth":14,"Contours":16,"Outline-off":18,"Path-comparison":22,"Subpasses":26,"DRLR":30,"Measurements":None}
INPUTS = ("inputsSha256","settingsSha256","studySha256")
MODES = {"valid":"validate","material3":"material","native3":"reference","validClock":"validate-present"}


def verify_visuals(v, identity):
    records = v["runs"]
    check(set(records)==set(IMAGES)|{"validClock","trace"},"Missing run")
    for name,run in records.items():
        check(run["mode"]==MODES.get(name,name) and (name=="trace" or run["exitCode"]==0) and run["status"]=="ran"
              and not run["uiErrors"],"Run did not finish: "+name)
        for field in INPUTS+("editorSha256","bundleSha256"):
            check(identity[field]==run[field],"Different "+field+": "+name)
        if name not in ("material3","native3"):
            check(run["levels"]==identity["levels"],"Changed shot: "+name)
    image = v["images"]
    check(image==v["validated"] and image["pathMismatches"]==[0,0,0] and image["idleChangedPixels"]>128
          and min(image["changedPixelsVsDetail"])>128,"Views, validation or idle motion")
    rows = v["matrix"]["cases"]
    check([(x["outline"],x["layer"]) for x in rows]==[(toggle,k) for toggle in [True,False] for k in range(6)]
          and len({x["sha256"] for x in rows[:6]})==6 and rows[0]["sha256"]==image["finalRgbSha256"]
          and v["matrix"]["outlineChangedPixels"]>128,"View selection")
    check(all(x["crossPathMismatches"]==[0,0] and x["driftMismatches"]==[0,0,0] for x in rows),
          "Cross-path or frozen-pose mismatch")
    ref = v["native"]["comparison"]
    check([x["path"] for x in ref]==list(PATHS) and len({x["referenceSha256"] for x in ref})==1 and
          all(x["referenceSha256"]==x["actualSha256"] and x["mismatchedPixels"]==x["maxChannelError"]==0
              for x in ref),"Native material mismatch")
    ui = v["ui"]
    check(ui["finalPath"]==2 and ui["frozen"] and all(ui["lightingDraws"])
          and ui["finalScene"].endswith("03-paths.azurelevel"),"UI path")
    for name in ("valid","validClock"):
        log = v["validation"][name]
        check(log["synchronization"] and not log["errors"] and not log["warnings"],"Sync validation")
    for key in (*display_replay.ENTRY,"launch-image"):
        verify_log(v["startup"][key]["events"],1 if key=="launch-image" else 6)
    clock = presentation(v["timing"],150,[])
    check(clock["stage"]=="first-pixel-out" and clock["observed"] and clock["adjacent"]
          and not clock["nonIncreasing"],"Clock coverage")
    check(set(v["shots"])==set(SHOTS) and v["shots"]["Measurements"]==v["imageReceipt"]["imageSha256"]
          and v["imageReceipt"]["identity"]==identity and v["imageReceipt"]["entry"]=="launcher",
          "Capture or identity mismatch")


def verify_checks(data):
    names = data["ctest"]
    check(len(set(names))==len(names)==31 and {"AzureEditor.NprStudy","AzurePlatform.WindowDisplay",
          "AzureRender.ShaderCatalogCompilation","AzureRender.ScenePipelineRegistry"} <= set(names), "CTest set")
    catalog = data["catalog"]
    check(catalog["passed"] and not catalog["cancelled"] and not catalog["exitCode"] and
          catalog["programs"]==catalog["byteExactPrograms"]==896, "Frozen SPIR-V")
    navigation = data["navigation"]
    check(navigation["passed"] and navigation["sixDirections"] and navigation["nativeCaptureRestored"]
          and navigation["heldWheelAdjustsSpeed"] and "focus" in navigation["exitCases"],"Input")
    center = data["center"]
    check(center["noArgumentWindow"] and center["resize"] and center["nativeClose"]
          and not center["validationErrors"], "Project center")


def verified_trace(current,earlier):
    result,previous = verify_trace(current),verify_trace(earlier)
    check(current["run"]["editorSha256"]!=earlier["run"]["editorSha256"] and
          all(current["run"][k]==earlier["run"][k] for k in INPUTS+("levels",)),"Wrong comparison run")
    check(current["programs"]==earlier["programs"] and
          all(result[k]==previous[k] for k in ("pixelsSha256","materialDraws","commonPostSha256")),
          "Different shaders, geometry or attachments")
    check(len(current["programs"])==26 and all(p["drawCount"]==121 and p["indexedDraws"]==12
          for p in result["paths"]),"Capture workload")
    return json.loads(json.dumps(result))


def capture_checks(root,build):
    log = build/"engine-regression-live.log"
    text = log.read_text(encoding="utf8",errors="replace")
    check("100% tests passed, 0 tests failed out of 31" in text, "Incomplete CTest run")
    nav, = (root/"navigation").glob("run-*/summary.json")
    data = dict(ctest=re.findall(r"Test\s+#\d+:\s+([\w.]+)\s+[.]+\s+Passed",text),ctestLog=sha(log),
                navigation=read(nav),center=read(root/"center/summary.json"),
                catalog={k:x for k,x in read(root/"catalog-frozen.log").items() if k not in ["run","command"]})
    verify_checks(data)
    return data

def entry_log(checkfile):
    from datetime import datetime
    receipt = read(checkfile)
    start = datetime.fromisoformat(receipt["startedUtc"]).timestamp()*1000.
    source = PROJECT/".azure/study-editor/logs/azurerender.log.jsonl"
    keys = ("Opened scene:", "Completed editor interface","Completed scene renderer","Pipeline cache saved",
            "Swapchain recreated","Compatible document reused","Editor viewport render extent:")
    records = [json.loads(line) for line in source.read_text(encoding="utf8").splitlines()]
    selected = [[round(x["timestamp_ms"]-start,3),x["message"]] for x in records
                if 0 < x["timestamp_ms"]-start <= receipt["seconds"]*1000 and x["message"].startswith(keys)]
    timing = read(checkfile.with_name("timing.json"))
    host = timing["cpuFrame"]
    totals = {k:host[k+"Milliseconds"] for k in ("frameSlotWait","acquire","submit","present")}
    check(abs(sum(totals.values())-sum(host["waitSamplesMs"]))<.001,"Unmatched CPU totals")
    return dict(startedUtc=receipt["startedUtc"], timingSha256=sha(checkfile.with_name("timing.json")),
                sceneLoad=timing["sceneLoad"],cpuWaitMs=totals,events=selected)


def verify_log(events,cycles):
    reuse = sum(msg.startswith("Compatible document reused") for _,msg in events)
    entered = [t for t,msg in events if msg.startswith("Completed editor interface")]
    first = [t for t,msg in events if msg=="Opened scene: 01-portrait"]
    saved = [msg for _,msg in events if msg.startswith("Pipeline cache saved")]
    check(len(entered)==len(first)==len(saved)==1 and entered[0]>first[0] and reuse==cycles*3 and
          "requests=1054, hits=1054" in saved[0] and not any(msg.startswith("Swapchain recreated")
          for _,msg in events),"Incomplete launcher log or rebuild")
    return round(entered[0]-first[0],3)


def capture_visuals(root,launch,identity):
    previews = PROJECT/".azure/review/Live"
    shots = {name:sha(previews/(name+".png")) for name in SHOTS}
    for name,index in SHOTS.items():
        source = LIVE_EDITOR.parent/"captures/editor_capture.png" if index is None else (
                 root/"images/frames"/f"frame_{index:06d}.png")
        check(sha(source)==shots[name],"Different local capture: "+name)
    runs = {name:metadata(root/name) for name in IMAGES+("trace","validClock")}
    clock = read(root/"validClock/timing.json")
    check(clock["samples"]==150,"Presentation validation frame count")
    receipts = {name:read(launch/name/"check.json") for name in (*display_replay.ENTRY,"launch-image")}
    for name,receipt in receipts.items():
        check(receipt["launcherSha256"]==sha(PROJECT/"OpenStudy.cmd") and receipt["identity"]==identity
              and receipt["displaySha256"]==sha(PROJECT/"study_window.py"),"Entry changed: "+name)
        for file,digest in receipt["rawSha256"].items():
            check(sha(launch/name/file)==digest,"Report changed: "+file)
    data = dict(runs=runs,shots=shots,imageReceipt=receipts["launch-image"],
                startup={n:entry_log(launch/n/"check.json") for n in receipts},
                validation={n:validation(root/n) for n in ("valid","validClock")},
                timing=clock["presentTiming"],images=audit_images(root/"images"),validated=audit_images(root/"validate-repeat"),
                matrix=audit_matrix(root/"matrix"),ui=audit_ui(root/"ui"),
                native=audit_material(root/"material3",root/"native3"))
    verify_visuals(data,identity)
    return data


def pack(out,root,launch,build):
    check(not out.exists(),"Choose a new archive")
    plan = editor_plan(LIVE_EDITOR)
    check_inputs(plan,LIVE_EDITOR)
    current = traces(root/"trace", read(LIVE_EDITOR.parent/"snapshot.json"))
    earlier = traces(launch/"trace", read(build/"live/snapshot.json"))
    trace = verified_trace(current,earlier)
    checks = capture_checks(root,build)
    visuals = capture_visuals(root,launch,plan["identity"])
    samples = {name:controls.compare(root,name) for name in controls.CASES}
    counts = controls.assess(samples,plan['identity'],visuals['matrix'])
    out.mkdir(parents=True)
    for name,data in zip(FILES,(current,earlier,visuals,checks,samples),strict=True):
        save(out/name,data)
    save(out/"review.json",dict(kind="npr-live-1",identity=plan["identity"],vulkan=trace,validation=counts,
                               files={name:sha(out/name) for name in FILES}))


def verify(out,local=False):
    record = read(out/"review.json")
    check(record["kind"]=="npr-live-1" and set(record["files"])==set(FILES),"Invalid package")
    for name,digest in record["files"].items():
        check(sha(out/name)==digest,"Archive digest: "+name)
    now,old,visuals,checks,samples = [unpack(out/name) for name in FILES]
    check(now["run"]==visuals["runs"]["trace"] and verified_trace(now,old)==record["vulkan"],"Trace identity")
    verify_checks(checks)
    identity = record["identity"]
    verify_visuals(visuals,identity)
    counts = controls.assess(samples,identity,visuals["matrix"])
    check(counts==record["validation"] and samples["valid"]["run"]==visuals["runs"]["valid"]
          and not any(counts["validate-repeat"]["pathErrors"]), "Validation comparison changed")
    cursor = out.with_name("2026-12-20-npr-cursor")
    check(read(cursor/"plan.json")["event"]==identity,"Editor and cursor trials differ")
    display_replay.audit(cursor,include_launch=True)
    for name in display_replay.ENTRY:
        run = unpack(cursor/(name+".json.gz"))
        log = visuals["startup"][name]
        check(log["timingSha256"]==run["raw"]["timing.json"] and log["startedUtc"]==run["receipt"]["startedUtc"],
              "Entry report identity")
        for key in ("launcherSha256","displaySha256","identity"):
            check(run["receipt"][key]==visuals["imageReceipt"][key],"Mixed launchers")
    if local:
        plan = editor_plan(LIVE_EDITOR)
        check(plan["identity"]==identity,"Local release identity")
        check_inputs(plan,LIVE_EDITOR)
        check(sha(PROJECT/"OpenStudy.cmd")==visuals["imageReceipt"]["launcherSha256"] and
              sha(PROJECT/"study_window.py")==visuals["imageReceipt"]["displaySha256"],"Local launch files")
        for name,digest in visuals["shots"].items():
            check(sha(PROJECT/".azure/review/Live"/(name+".png"))==digest,"Local image: "+name)
    return record


if __name__=="__main__":
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("archive",type=Path)
    cli.add_argument("--export",nargs=3,type=Path,metavar=("ACCEPTANCE","ENTRY","BUILD"))
    cli.add_argument("--local",action="store_true")
    args = cli.parse_args()
    if args.export:
        pack(args.archive,*args.export)
    report = verify(args.archive,args.local)
    print("Verified archive",report["identity"]["editorSha256"],report["vulkan"]["pixelsSha256"])
    for case,summary in report["validation"].items():
        print("Strict image comparison",case,"mismatched frames",summary["frames"],"peak",summary["peak"])
