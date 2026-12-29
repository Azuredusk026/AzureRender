"""测量 Player 整帧与毛发 GPU 时间，不读回图片。"""
import argparse
import csv
import json
import math
import os
from pathlib import Path
import shutil
from statistics import fmean
import subprocess
import time

from reel import ENGINE, SOURCE, inputs, project_inputs, require, reserve, write
from replay_plan import ROUND, ROUTES, schedule, strokes

PASSES = {"strands.guides.mask", "strands.guides.body", "strands.guides.tail", "strands.ribbons", "strands.resolve"}


def distribution(values):
    samples=sorted(map(float,values))
    require(samples and all(0<=v<10000 and math.isfinite(v) for v in samples), "无效帧时间")
    def percentile(fraction):
        at=(len(samples)-1)*fraction
        i=math.floor(at)
        return samples[i]+(samples[math.ceil(at)]-samples[i])*(at-i)
    return {"count":len(samples),"mean":fmean(samples),"median":percentile(.5),"p95":percentile(.95),
            "p99":percentile(.99),"max":samples[-1],"over16_667":sum(v>1000/60 for v in samples)}


def summarize(folder, mode, count, skip, passes):
    read=lambda file:json.loads((folder/file).read_bytes())
    timing=read("gpu.json")
    report=read("runtime.json")
    require(timing["samples"]==count and (timing["width"],timing["height"])==(1920,1080), "渲染样本缺失")
    require(timing["framePacing"]["presentMode"]=="OFFSCREEN" and timing["framePacing"]["maximumRate"]==0,
            "测量要求离屏且关闭限帧")
    require(report["scene"]=="ember-grove" and not report["scriptErrors"] and not report["presentationErrors"],
            "场景或脚本异常")
    require(len(read("actions.json")["actions"])==report["replayedActions"],"按键回放不完整")
    with (folder/"gpu.csv").open(encoding="utf-8",newline="") as stream:
        rows=list(csv.DictReader(stream))
    require(len(rows)==count and all(int(row["frame"])==i for i,row in enumerate(rows,1)),
            "GPU 帧次序变化或样本缺失")
    cpu=timing["cpuFrame"]
    require(cpu["completedFrames"]==count and cpu["sampleOffsetFrame"]<=skip,"CPU 样本不足")
    work=cpu["workSamplesMs"][skip-cpu["sampleOffsetFrame"]:]
    gpu=[float(row["frameMs"]) for row in rows[skip:]]
    summary=dict(mode=mode,device=timing["gpu"],discarded=skip,samples=count-skip,
                 cpuWorkMs=distribution(work),gpuMs=distribution(gpu),
                 cpuOver8=sum(v>8.0 for v in work),gpuOver16_6=sum(v>16.6 for v in gpu))
    require(summary["cpuWorkMs"]["count"]==count-skip,"CPU 计数不一致")
    if mode == "session":
        summary["rounds"] = []
        for start in range(0, len(gpu), ROUND):
            times = gpu[start:start+ROUND]
            cpu_times = work[start:start+ROUND]
            require(len(times) == ROUND and len(cpu_times) == ROUND, "循环采样不完整")
            summary["rounds"].append(dict(firstFrame=skip+start+1, gpuMs=distribution(times),
                                          cpuWorkMs=distribution(cpu_times), cpuOver8=sum(t>8 for t in cpu_times),
                                          gpuOver16_6=sum(t>16.6 for t in times)))
    if passes:
        frames=(folder/"gpu.passes.jsonl").read_text(encoding="utf-8").splitlines()
        require(len(frames)==count,"GPU 逐遍记录不完整")
        measurements=[]
        for index,line in enumerate(frames[skip:],skip+1):
            row=json.loads(line)
            require(row["frame"]==index,"GPU 帧次序变化")
            executed=[p for p in row["passes"] if p["name"].startswith("strands.")]
            sample={p["name"]:p["milliseconds"] for p in executed if p["available"]}
            require(len(executed)==len(sample) and set(sample)==(set() if mode=="mesh" else PASSES),
                    "毛发遍缺失、重复或无法计时")
            measurements.append(sample)
        summary["strandsMs"]=distribution(sum(s.values()) for s in measurements)
        summary["guidesMs"]=distribution(sum(t for k,t in s.items() if k.startswith("strands.guides."))
                                         for s in measurements)
        summary["passes"]={k:distribution(s[k] for s in measurements) for k in sorted(measurements[0])}
    return summary


def run(folder, mode, args):
    folder.mkdir(parents=True)
    player=args.player.resolve()
    project=folder/"project"
    shutil.copytree(args.source/"assets",project/"assets")
    shutil.copyfile(args.source/"project.azureproject",project/"project.azureproject")
    manifest=json.loads((project/"project.azureproject").read_bytes())
    actions=[dict(frame=0,action="focus",focused=True)]
    for frame,name in schedule(mode, args.warmup):
        key=manifest["runtime"]["input"][name][0]
        actions.extend(dict(frame=frame+j,action="key",key=key,down=j==0) for j in range(2))
    write(folder/"actions.json",dict(schemaVersion=1,actions=actions))
    count=args.warmup+args.frames
    cmd=list(map(str,[player,"--project",project/"project.azureproject","--headless","--resource-root",folder,
         "--save-root",folder/"save","--width",1920,"--height",1080,"--fixed-frame-step","--capture-fps",60,
         "--set","runtime.maxFrameRate=0","--game-actions",folder/"actions.json","--qa-camera","scene",
         "--qa-light","scene","--smoke-frames",count,"--runtime-report",folder/"runtime.json",
         "--gpu-timing" if args.whole else "--gpu-pass-timing","--gpu-timing-output",folder/"gpu.json"]))
    if mode=="dense-stroke":
        write(folder/"steps.json",strokes(args.warmup+1,count-2))
        cmd.extend(["--validation-script",str(folder/"steps.json"),"--validation-report",str(folder/"validation.json")])
    env=dict(os.environ,PATH=str(player.parent)+os.pathsep+os.environ["PATH"])
    snapshot=inputs(player,project)
    write(folder/"inputs.json",dict(**snapshot,command=cmd))
    start=time.perf_counter()
    with (folder/"player.log").open("wb") as log:
        subprocess.run(cmd,stdout=log,stderr=subprocess.STDOUT,cwd=folder,env=env,check=True,timeout=130)
    duration=time.perf_counter()-start
    text=(folder/"player.log").read_text(encoding="utf-8",errors="replace")
    require("Allocator after unload: buffers=0 images=0" in text and not any(tag in text for tag in
            ("VUID-","SYNC-HAZARD","Validation Error","VK_ERROR_DEVICE_LOST")), "资源回收或同步异常")
    require(snapshot==inputs(player,project) and snapshot["project"]==project_inputs(args.source),"运行期间输入变化")
    data=summarize(folder, mode, count, args.warmup, not args.whole)
    if mode=="dense-stroke":
        report=json.loads((folder/"validation.json").read_bytes())
        require(report["passed"] and report["completedSteps"]==report["plannedSteps"], "最高密度指针回放失败")
        events=[step["event"] for step in json.loads((folder/"steps.json").read_bytes())["steps"]
                if step["op"]=="input"]
        seen=[step["value"] for step in report["steps"] if isinstance(step["value"], dict)]
        require(len(events)==len(seen) and sum(not event["down"] for event in events)==3
                and all(result["domain"]=="game-ui" and not result["owned"]
                        and all(result[k]==event[k] for k in ("x","y","down"))
                        for event,result in zip(events,seen)), "指针输入与计划不符或被界面占用")
        data["pointerSteps"]=report["completedSteps"]
        data["pointerEvents"]=len(events)
    data["processSecondsIncludingStartup"]=duration
    write(folder/"result.json",data)
    print(mode, "GPU",data["gpuMs"]["median"], "CPU",data["cpuWorkMs"]["median"], flush=True)
    return data


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player",type=Path,default=ENGINE/"build/ninja-msvc-release/AzurePlayer.exe")
    parser.add_argument("--source",type=Path,default=SOURCE)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--name",required=True)
    parser.add_argument("--modes",nargs="+",choices=ROUTES,default=["mesh","low","default","high"])
    parser.add_argument("--whole",action="store_true",help="关闭逐遍查询，只记录整帧")
    parser.add_argument("--warmup",type=int,default=100)
    parser.add_argument("--frames",type=int,default=300)
    args=parser.parse_args()
    require(20<=args.warmup<=300, "预热帧数超出范围")
    if "session" in args.modes:
        require(args.modes==["session"] and args.frames==3*ROUND and args.whole,
                "连续运行使用 --modes session --frames 7200 --whole")
    else:
        require(30<=args.frames<=1800, "采样帧数超出范围")
    require("tour" not in args.modes or args.frames<=1440,"演示镜头长度为 1,440 帧")
    require("dense-stroke" not in args.modes or (args.frames>=180 and args.warmup>=90),
            "三次抚摸需要至少 90 帧相机过渡和 180 帧采样")
    task=args.run.resolve()
    require(task.parent==(ENGINE/"build/runs").resolve() and (task/"budget.json").is_file(),"请指定受管任务")
    folder=(task/"measure"/args.name).resolve()
    require(folder.parent==task/"measure","请使用独立目录名")
    reserve(task,len(args.modes)*48)
    rows=[run(folder/mode,mode,args) for mode in args.modes]
    write(folder/"measurements.json",rows)


if __name__=="__main__":
    main()
