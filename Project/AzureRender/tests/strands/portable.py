"""解包试玩版，在含中文和空格的独立目录经正式启动器验证运行与窗口呈现。"""
import argparse
import csv
import json
import os
from pathlib import Path
import re
import subprocess
import time
from zipfile import ZipFile

from measure import distribution
from reel import ENGINE, SOURCE, digest, project_inputs, require, reserve, write


def unpack(archive, target, run):
    with ZipFile(archive) as source:
        items = source.infolist()
        reserve(run, 128 + sum(i.file_size for i in items) // 2**20)
        for item in items:
            path = (target/item.filename).resolve()
            require(target in path.parents and ":" not in item.filename, "压缩包路径无效")
        source.extractall(target)
    roots = list(target.rglob("game_manifest.json"))
    require(len(roots) == 1, "缺少唯一的游戏清单")
    return roots[0].parent


def display_samples(timing, skip, frames):
    if not timing:
        return {"status":"not requested"}
    summary={k:v for k,v in timing.items() if k!="series"}
    samples=sorted((s for s in timing["series"] if s["frame"]>skip),key=lambda s:s["frame"])
    stamps=[s for s in samples if s["ns"]>0]
    summary.update(reports=len(samples),nonzero=len(stamps))
    # A missing timestamp does not tell us whether the corresponding image was
    # displayed. Count valid reports but never turn a partial series into FPS.
    if [s["frame"] for s in stamps]!=list(range(skip+1,frames+1)) or len(stamps)!=len(samples):
        return summary
    # A queue return and an actual display stage report have different clocks.
    # Do not mix clocks across a resize or a presentation domain reset.
    if len(stamps)>1 and len({(s["domain"],s["domainId"],s["epoch"],s["generation"]) for s in stamps})==1:
        dt=[(b["ns"]-a["ns"])*1e-6 for a,b in zip(stamps,stamps[1:])]
        if min(dt)>0 and max(dt)<10000:
            summary.update(stageIntervalMs=distribution(dt),reportsPerSecond=1000*len(dt)/sum(dt),
                           firstFrame=stamps[0]["frame"],lastFrame=stamps[-1]["frame"])
    return summary


def inspect(folder, package, mode, frames, actions):
    report = json.loads((folder/"runtime.json").read_bytes())
    require(report["scene"] == "ember-grove" and report["replayedActions"] == len(actions), "场景或输入回放异常")
    require(not report["scriptErrors"] and not report["presentationErrors"], "脚本或表现层异常")
    log = (package/"captures/game-startup.log").read_text(encoding="utf-8",errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and not any(tag in log for tag in
            ("VUID-", "Validation Error", "SYNC-HAZARD", "VK_ERROR_DEVICE_LOST")), "渲染或回收异常")
    gpu = json.loads((folder/"timing.json").read_bytes())
    pacing = gpu["framePacing"]
    require(gpu["samples"] == frames, "计时帧数不符")
    require((pacing["presentMode"]=="OFFSCREEN") == (mode=="offscreen"), "未使用目标呈现方式")
    with (folder/"timing.csv").open(newline="",encoding="utf-8") as stream:
        rows=list(csv.DictReader(stream))
    require(len(rows) == frames and all(int(row["frame"])==i for i,row in enumerate(rows,1)),
            "窗口 GPU 帧次序变化或计时缺失")
    skip = min(frames//4, 120)
    cpu = gpu["cpuFrame"]
    require(cpu["sampleOffsetFrame"]<=skip and cpu["completedFrames"]==frames,"CPU 帧数不符")
    start = skip-cpu["sampleOffsetFrame"]
    work = cpu["workSamplesMs"][start:]
    total = cpu["totalSamplesMs"][start:]
    elapsed = [float(row["frameMs"]) for row in rows[skip:]]
    require(len(work)==len(total)==len(elapsed), "CPU 与 GPU 样本数不一致")
    summary = {"mode":mode, "device":gpu["gpu"], "viewport":[gpu["width"],gpu["height"]],
               "presentMode":pacing["presentMode"],"vsync":pacing["vsync"],"limit":pacing["maximumRate"],
               "frames":frames,"discarded":skip,"gpuMs":distribution(elapsed),
               "cpuWorkMs":distribution(work),"cpuTotalMs":distribution(total),
               "cpuOver8":sum(v>8.0 for v in work),"gpuOver16_6":sum(v>16.6 for v in elapsed)}
    summary["display"]=display_samples(gpu.get("presentTiming"),skip,frames)
    loaded=re.search(r"Pipeline cache loaded: bytes=(\d+), state=(\w+), profile=(\d+)", log)
    if loaded:
        summary["cache"]=dict(bytes=int(loaded[1]),state=loaded[2],profile=loaded[3])
    initialized=re.search(r"Completed scene renderer in (\d+) ms",log)
    if initialized:
        summary["sceneStartupMs"]=int(initialized[1])
    intervals = [dt for frame,dt in zip(pacing["presentReturnFrames"],pacing["presentReturnIntervalsMs"],strict=True)
                 if frame>skip]
    if intervals and mode=="window":
        summary["presentReturnMs"] = distribution(intervals)
        summary["presentReturnsPerSecond"] = 1000/summary["presentReturnMs"]["mean"]
    return summary


def test(folder, archive, run, mode, frames, reuse=None, limit=None):
    folder.mkdir(parents=True)
    if reuse:
        reserve(run,128)
        previous=json.loads((reuse/"launch.json").read_bytes())
        require(previous["archive"]==digest(archive), "原窗口使用了不同的归档")
        package=(reuse/"移动目录 Ember Grove"/"EmberGrove").resolve()
        require(reuse in package.parents, "复测目录越界")
        meta=package/"game_manifest.json"
        with ZipFile(archive) as zipped:
            require(meta.read_bytes()==zipped.read("EmberGrove/game_manifest.json"), "解压清单发生变化")
        for item in json.loads(meta.read_bytes())["files"]:
            path=(package/item["path"]).resolve()
            require(package in path.parents and digest(path)==item["sha256"], "解压目录发生变化 "+item["path"])
    else:
        package = unpack(archive, (folder/"移动目录 Ember Grove").resolve(), run)
    manifest = json.loads((package/"game_manifest.json").read_bytes())
    game = package/"game"
    title = manifest["entry"]
    require(title=="暮林小熊猫.exe" and (package/title).is_file(), "中文入口不符")
    project = json.loads((game/"project.azureproject").read_bytes())
    original = project_inputs(SOURCE)
    media = project_inputs(game)
    for path, sha in original.items():
        if path.startswith("assets/") and not path.endswith(".azmeta"):
            require(media.get(path) == sha, "工程资产有变化 " + path)
    actions = [dict(frame=0, action="focus", focused=True)]
    keys = [(8,"spin"),(40,"gust"),(frames//2,"gust"),(frames-30,"reset")]
    for frame, name in keys:
        key = project["runtime"]["input"][name][0]
        actions.extend(dict(frame=frame+j,action="key",key=key,down=j==0) for j in range(2))
    write(folder/"actions.json", dict(schemaVersion=1, actions=actions))
    cmd = list(map(str, [package/title, "--no-error-dialog","--save-root",folder/"save",
           "--runtime-report",folder/"runtime.json","--game-actions",folder/"actions.json",
           "--smoke-frames",frames,"--gpu-timing","--gpu-timing-output",folder/"timing.json"]))
    cmd += ["--headless"] if mode=="offscreen" else ["--present-timing"]
    if limit is not None:
        cmd.extend(["--set",f"runtime.maxFrameRate={limit}"])
    win = Path(os.environ["SystemRoot"])
    env = dict(os.environ, PATH=os.pathsep.join(map(str,[win/"System32",win])))
    write(folder/"launch.json", dict(command=cmd, path=env["PATH"],archive=digest(archive),launcher=digest(package/title)))
    startup=package/"captures/game-startup.log"
    if reuse and not (reuse/"startup.log").is_file():
        (reuse/"startup.log").write_bytes(startup.read_bytes())
    begin = time.perf_counter()
    subprocess.run(cmd,cwd=folder,env=env,check=True,timeout=108)
    result=inspect(folder,package,mode,frames,actions)
    (folder/"startup.log").write_bytes(startup.read_bytes())
    if limit is not None:
        require(result["limit"]==limit, "启动器未采用目标帧率上限")
    result["secondsWithStartup"]=time.perf_counter()-begin
    write(folder/"result.json", result)
    print(mode, result["viewport"], result["presentMode"], result["gpuMs"]["median"],
          result.get("presentReturnsPerSecond"), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--name",required=True)
    parser.add_argument("--archive", type=Path,default=ENGINE/"dist/ember-grove/EmberGrove.zip")
    parser.add_argument("--mode",choices=["offscreen","window"],default="offscreen")
    parser.add_argument("--frames",type=int,default=720)
    parser.add_argument("--reuse", help="复用同一归档的解压目录和管线缓存。启动前核对整包摘要")
    parser.add_argument("--limit", type=int, choices=range(0,251), metavar="FPS")
    args = parser.parse_args()
    run = args.run.resolve()
    require(run.parent==(ENGINE/"build/runs").resolve() and (run/"budget.json").is_file(),"请指定受管任务")
    folder=(run/"portable"/args.name).resolve()
    require(folder.parent == run/"portable" and 160<=args.frames<=1500,"目录或帧数无效")
    previous=None
    if args.reuse:
        previous=(run/"portable"/args.reuse).resolve()
        require(previous.parent==run/"portable" and previous!=folder,"复测要求同一任务下独立的结果目录")
    test(folder, args.archive.resolve(),run,args.mode,args.frames,previous,args.limit)


if __name__=="__main__":
    main()
