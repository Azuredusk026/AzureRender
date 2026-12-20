"""Collect a counterbalanced within-process pilot. All material and timing inputs stay frozen."""
import argparse
import os
from pathlib import Path
import random
import subprocess
import time

from audit import PATHS, check, read, timing_summary
from evidence import HERE, PROJECT, save, sha, timing
from fixed_shot import EDITOR, WORKLOAD, check_inputs, protocol, sensor, utc
from run import preview, scene, startup, write

SYMBOLS = "TSD"
PAIRS = ("ST","DT","DS")
SEED = 20261221
WARMUP, PERIOD, SKIP, KEEP = 320,320,80,240
TOTAL = WARMUP+6*4*PERIOD+2
FIXED = HERE.parents[1]/"evidence/2026-12-20-npr-blocks"


def design():
    # Six labels and a balanced Latin square. Across launches, each ordered pair
    # of distinct four-period sequences occurs once as immediate neighbours.
    labels = [u+v+v+u for x,y in PAIRS for u,v in [(x,y),(y,x)]]
    rng = random.Random(SEED)
    rng.shuffle(labels)
    return [[labels[(offset+k)%6] for k in (0,1,5,2,4,3)] for offset in range(6)]


def plan():
    return dict(schemaVersion=1, purpose="within-process-pilot", seed=SEED, launches=design(),
                paths=dict(zip(SYMBOLS,PATHS)), comparisons=list(PAIRS), initial=WARMUP, period=PERIOD, skip=SKIP,
                keep=KEEP, total=TOTAL, reference="third-minus-second", primary="localGpuMs", secondary=["frameGpuMs","cpuUs"],
                fixedPlanSha256=sha(FIXED/"plan.json"), previousResultsSha256=sha(FIXED/"results.json"),
                sourceSha256=sha(Path(__file__)), identity=protocol()["identity"],
                lock="stop at invalid workload or missing sample and keep the failed launch")


def actions(number):
    schedule = "".join(design()[number-1])
    return [scene(2,2)]+[preview(WARMUP+1+PERIOD*k,path=SYMBOLS.index(symbol)) for k,symbol in enumerate(schedule)]


def command():
    return ["AzureRender.exe","--editor-project","project.azureproject","--editor-close-policy","discard",
            "--width","1920","--height","1080","--runtime-report","runtime.json","--smoke-frames",str(TOTAL),
            "--gpu-timing","--gpu-timing-output","timing.json","--editor-actions","actions.json"]


def validate(data, number, spec):
    run, report, live = (data[k] for k in ("run","report","live"))
    check(data["number"]==number and spec["launches"]==design() and data["actions"]==actions(number),"Sequence")
    check(run["command"]==command() and run["sourceSha256"]==spec["sourceSha256"] and
          run["identity"]==spec["identity"] and run["exitCode"]==0 and not run["visible"],"Launch identity")
    summary = timing_summary(run,report,live,data["rows"],data["actions"])
    check(all(report[k]==v for k,v in WORKLOAD.items()) and report["samples"]==TOTAL and
          not report["gpuPassTimings"] and report["presentTiming"] is None and
          summary["maxRate"]==120 and summary["vsync"] and summary["presentMode"]=="FIFO","Workload")
    check(all(live[k]==v for k,v in dict(active=True,frozen=True,seconds=.7,layer=0,clean=True,
          strength=1,outline=True,dynamicSupported=True,path=SYMBOLS.index(design()[number-1][-1][-1]),
          scene="assets:/03-paths.azurelevel").items()),"Shot differs")
    for key in ("before","after"):
        check(data[key]["gpu"]==report["gpu"]=="NVIDIA GeForce RTX 4060 Laptop GPU" and
              data[key]["driver"]=="595.79","Device")


def collect(out, number, file, exe):
    spec = read(file)
    check(spec==plan(),"Changed schedule or dependency")
    old = read(FIXED/"plan.json")
    check_inputs(old,exe)
    out.mkdir(parents=True,exist_ok=False)
    env = dict(os.environ,AZURERENDER_RESOURCE_ROOT=str(exe.parent),AZURERENDER_EDITOR_CONFIG=str(out/"config"),
               VK_LOADER_LAYERS_DISABLE="~implicit~",VK_LOADER_DRIVERS_SELECT="*nv-vk64*")
    for name in ("AZURERENDER_EDITOR_UI_ACTIONS","VK_INSTANCE_LAYERS","VK_LAYER_SETTINGS_PATH"):
        env.pop(name,None)
    paths = {"AzureRender.exe":exe,"project.azureproject":PROJECT/"project.azureproject",
             "runtime.json":out/"runtime.json","timing.json":out/"timing.json",
             "actions.json":write(out/"actions.json",actions(number))}
    cmd = [str(paths.get(key,key)) for key in command()]
    before = sensor()
    save(out/"before.json",before)
    receipt = dict(status="running",mode="pace",kind="within-process-pilot",startedUtc=utc(),command=cmd,
                   visible=False,identity=spec["identity"],sourceSha256=spec["sourceSha256"],uiErrors=[])
    write(out/"run.json",receipt)
    start = time.monotonic()
    with (out/"editor.log").open("wb") as log:
        result = subprocess.run(cmd,cwd=out,env=env,startupinfo=startup(True),timeout=460,
                                stdout=log,stderr=subprocess.STDOUT)
    after = sensor()
    save(out/"after.json",after)
    receipt.update(exitCode=result.returncode,wallSeconds=time.monotonic()-start)
    result.check_returncode()
    report = read(out/"runtime.json")
    receipt.update(status="ran",uiErrors=report["editorWorkspace"]["uiErrors"])
    write(out/"run.json",receipt)
    record = dict(number=number,planSha256=sha(file),before=before,after=after,**timing(out))
    record["run"]["rawSha256"]["timing.csv"] = sha(out/"timing.csv")
    validate(record,number,spec)
    check_inputs(old,exe)
    save(out/"switch.json.gz",record)
    print("Verified",number,TOTAL,record["live"]["lightingDraws"])


if __name__=="__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode",choices=["freeze","collect"])
    parser.add_argument("--plan",type=Path,required=True)
    parser.add_argument("--launch",type=int,choices=range(1,7))
    parser.add_argument("--output",type=Path)
    parser.add_argument("--exe",type=Path,default=EDITOR)
    args = parser.parse_args()
    if args.mode=="freeze":
        save(args.plan,plan())
    else:
        if not args.launch or not args.output:
            parser.error("Use --launch and a new --output directory")
        collect(args.output.resolve(),args.launch,args.plan,args.exe.resolve(strict=True))
