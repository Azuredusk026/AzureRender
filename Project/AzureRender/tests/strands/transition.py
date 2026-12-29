"""在同一个 Player 进程中切换生长面，复查关卡提交、渲染资源和脚本服务。"""
import argparse
import itertools
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

from reel import ENGINE, SOURCE, inputs, require, reserve, write
from stability import read


def actions(source):
    manifest=read(source/"project.azureproject")
    result=[dict(frame=0,action="focus",focused=True)]
    for i,name in enumerate(("swatch","grove","swatch","grove")):
        ref="assets:/"+name+".azurelevel"
        at=22+i*112
        result.extend([dict(frame=at,action="preload-level",reference=ref),
                       dict(frame=at+44,action="load-level",reference=ref),
                       dict(frame=at+45,action="wait-level",reference=ref,timeoutFrames=240)])
        if name=="grove":
            # An active camera controller must be able to resolve its service again.
            key=manifest["runtime"]["input"]["gust"][0]
            for j in range(2):
                result.append(dict(frame=at+68+j,action="key",key=key,down=j==0))
    return result


def check(folder, events, synchronous):
    report=read(folder/"runtime.json")
    require(report["replayedActions"]==len(events) and report["scene"]=="ember-grove"
            and report["activeScripts"]==1, "没有回到角色关卡")
    frames=report["routeFrames"]
    require(frames and all(not f["scriptErrors"] and not f["loadError"] and not f["presentationErrors"]
                           for f in frames), "切换途中出现错误")
    stages=[name for name,_ in itertools.groupby(f["levelReference"] for f in frames)]
    expected=["assets:/"+name+".azurelevel" for name in ("grove","swatch","grove","swatch","grove")]
    require(stages==expected,"实际关卡序列不符 "+str(stages))
    lines=(folder/"gpu.passes.jsonl").read_text(encoding="utf-8").splitlines()
    runs=[]
    for line in lines:
        row=json.loads(line)
        names=[p["name"] for p in row["passes"] if p["available"]]
        surfaces=sorted(n.split(".",2)[2] for n in names if n.startswith("strands.guides."))
        if not surfaces:
            continue
        require(names.count("strands.ribbons")==names.count("strands.resolve")==1 and
                names.index("strands.ribbons")<names.index("strands.resolve")<names.index("main-temporal-resolve"),
                "切换后毛发合成次序不符")
        if not runs or surfaces!=runs[-1]["surfaces"]:
            runs.append(dict(start=row["frame"],surfaces=surfaces,frames=0))
        runs[-1]["frames"]+=1
    require([s["surfaces"] for s in runs]==[["body","mask","tail"],["swatch"]]*2+[["body","mask","tail"]]
            and min(s["frames"] for s in runs)>=15, "生长面驻留异常 "+str(runs))
    log=(folder/"player.log").read_text(encoding="utf-8",errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and not any(t in log for t in
            ("VUID-", "Validation Error", "SYNC-HAZARD", "VK_ERROR_DEVICE_LOST")), "同步或回收异常")
    sync="Current Enables: VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in log
    require(sync or not synchronous,"未启用 Vulkan 同步校验")
    cpu=read(folder/"gpu.json")["cpuFrame"]
    total=cpu["totalSamplesMs"]
    require(cpu["sampleOffsetFrame"]==0 and len(total)==len(lines),"回放计时缺失")
    cache=re.search(r"Pipeline cache loaded: bytes=(\d+), state=(\w+), profile=(\d+)",log)
    require(cache,"缺少管线缓存记录")
    return dict(sync=sync,levels=stages,runs=runs,rendered=sum(s["frames"] for s in runs),
                frames=len(lines),delayed=report["replayDelayedFrames"],actions=report["replayedActions"],
                cacheBytes=int(cache[1]),cacheRead=cache[2],profile=cache[3],peakFrameMs=max(total),
                peakFrame=total.index(max(total))+1,
                pipelineBuildMs=[float(x) for x in re.findall(r"createGraphicsPipeline complete: ([\d.]+) ms",log)])


def run(folder, player, source, sync, reuse):
    folder.mkdir(parents=True)
    if reuse:
        prior=(folder.parent/reuse).resolve()
        require(prior.parent==folder.parent and (prior/"result.json").is_file(),"只能复用已验证的同一任务关卡")
        project=prior/"project"
        match=read(prior/"inputs.json")
        require(all(match[k]==v for k,v in inputs(player,source).items()),"复测前工程或运行时发生变化")
    else:
        project=folder/"project"
        shutil.copytree(source/"assets",project/"assets")
        shutil.copyfile(source/"project.azureproject",project/"project.azureproject")
    saved=inputs(player,project)
    events=actions(project)
    write(folder/"actions.json",dict(schemaVersion=1,actions=events))
    cmd=list(map(str,[player,"--project",project/"project.azureproject","--headless","--resource-root",folder,
        "--save-root",folder/"save","--width",1280,"--height",720,"--set","runtime.maxFrameRate=0",
        "--fixed-frame-step","--capture-fps",60,"--game-actions",folder/"actions.json","--smoke-frames",1100,
        "--runtime-report",folder/"runtime.json","--gpu-pass-timing","--gpu-timing-output",folder/"gpu.json"]))
    write(folder/"inputs.json",dict(**saved,command=cmd))
    env=dict(os.environ,PATH=str(player.parent)+os.pathsep+os.environ["PATH"])
    if sync:
        (folder/"vk_layer_settings.txt").write_text(
            "khronos_validation.validate_sync = true\nkhronos_validation.report_flags = error,warn,info\n"
            "khronos_validation.debug_action = VK_DBG_LAYER_ACTION_LOG_MSG\nkhronos_validation.log_filename = stdout\n",
            encoding="utf-8")
        env.update(VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation",VK_LAYER_SETTINGS_PATH=str(folder),
                   VK_KHRONOS_VALIDATION_VALIDATE_SYNC="true")
    with (folder/"player.log").open("wb") as log:
        subprocess.run(cmd,cwd=folder,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=127)
    require(saved==inputs(player,project)==inputs(player,source),"输入版本不同")
    result=check(folder,events,sync)
    if reuse:
        cold=check(prior,events,sync)
        require(result["cacheBytes"] and result["cacheRead"]=="loaded" and cold["profile"]==result["profile"],
                "未命中同一运行环境的管线缓存")
        write(folder/"cold.json",cold)
    write(folder/"result.json",result)
    print(result)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--name",required=True)
    parser.add_argument("--source",type=Path,default=SOURCE)
    parser.add_argument("--player",type=Path,required=True)
    parser.add_argument("--sync",action="store_true")
    parser.add_argument("--reuse",help="用同一任务已验收的工程目录重开 Player")
    args=parser.parse_args()
    task=args.run.resolve()
    require(task.parent==(ENGINE/"build/runs").resolve() and (task/"budget.json").is_file(),"请指定受管任务")
    folder=(task/"transition"/args.name).resolve()
    require(folder.parent==task/"transition","请使用独立目录名")
    reserve(task,160)
    run(folder,args.player.resolve(),args.source.resolve(),args.sync,args.reuse)
