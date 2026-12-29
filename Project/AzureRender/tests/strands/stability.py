"""复查无脚本绒面和静止耳缘。可选原生单帧和双倍尺寸超采样作为对照。"""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess

import numpy as np
from PIL import Image

from reel import ENGINE, SOURCE, digest, inputs, project_inputs, require, reserve, write

FIRST = 121
AA = {"swatch":3, "ear":3, "single":0, "super":2}


def read(path):
    return json.loads(path.read_bytes())


def snapshot(folder, source, mode):
    project=folder/"project"
    shutil.copytree(source/"assets",project/"assets")
    samples=16 if mode=="ear" else 1
    manifest=source/("swatch.azureproject" if mode=="swatch" else "project.azureproject")
    shutil.copyfile(manifest,project/"project.azureproject")
    scene_path=project/"assets"/("swatch.azurelevel" if mode=="swatch" else "grove.azurelevel")
    scene=read(scene_path)
    if mode!="swatch":
        scene["renderSettings"]["antiAliasing"]=AA[mode]
        for node in scene["nodes"]:
            fields=node["components"]
            if "azure.mesh-strands" in fields:
                fields["azure.mesh-strands"]["data"]["wind"]=[0,0,0]
            if node["id"]=="camera":
                del fields["azure.script"],fields["azure.game-ui"]
                fields["azure.transform"]["data"].update(translation=[-1.0393142,2.2286908,1.6528908],
                                                         rotation=[3.1368075,-16.975995,.9166948])
        write(scene_path,scene)
    # The validation service consumes one step for each Player frame.
    steps=[dict(op="wait-until",name="engine.frameCount",equals=FIRST-1,timeoutMs=45000)]
    steps.extend(dict(op="screenshot",label=f"surface-{i:03d}") for i in range(FIRST,FIRST+samples))
    steps.extend([dict(op="assert",name="engine.frameCount",equals=FIRST+samples),
                  dict(op="assert",name="engine.screenshots",equals=samples)])
    write(folder/"steps.json",dict(schemaVersion=1,steps=steps))
    return project,scene["id"],samples


def luminance(path):
    with Image.open(path) as image:
        require(image.size==(1920,1080),"分辨率不符")
        rgb=np.asarray(image)[...,:3].astype(np.float32)
    return rgb[...,0]*.2126+rgb[...,1]*.7152+rgb[...,2]*.0722


def high_contrast(first):
    edge=np.zeros_like(first,dtype=bool)
    edge[1:-1,1:-1]=np.maximum(np.abs(first[1:-1,:-2]-first[1:-1,2:]),
                                np.abs(first[:-2,1:-1]-first[2:,1:-1]))>=12
    require(int(edge.sum())>=10000,"有效高反差像素不足")
    return edge


def flicker(files):
    first=luminance(files[0])
    edge=high_contrast(first)
    histogram=np.zeros(256,dtype=np.int64)
    last=first
    total=0.
    max_delta=0.
    for path in files[1:]:
        current=luminance(path)
        diff=np.abs(current[edge]-last[edge])
        histogram+=np.bincount(np.rint(diff).astype(np.uint8),minlength=256)
        total+=diff.sum(dtype=np.float64)
        max_delta=max(max_delta,float(diff.max()))
        last=current
    count=int(histogram.sum())
    return dict(frames=len(files),highContrastPixels=int(edge.sum()),pairs=count,
                meanAbsoluteLuma=float(total/count),peakAbsoluteLuma=max_delta,
                roundedP99=int(np.searchsorted(histogram.cumsum(),count*.99)),
                roundedOver8=float(histogram[9:].sum()/count))


def spatial(temporal, control, expected):
    """比较显示编码值。两倍分辨率的引擎输出仅作为参照。"""
    planes={}
    config=None
    for mode in ("ear","single","super"):
        folder=(temporal if mode=="ear" else control)/mode
        case=read(folder/"inputs.json")
        require(case["source"]==expected["project"],"未使用同一套制作资产")
        require(all(case[k]==expected[k] for k in ("player","libraries","shaders")),"渲染环境变化")
        level=read(folder/"project/assets/grove.azurelevel")
        require(level["renderSettings"].pop("antiAliasing")==AA[mode],"抗锯齿配置不符")
        if config is None:
            config=level
        require(config==level,"抗锯齿以外的场景设置发生了变化")
        shot=folder/"captures"/f"surface-{FIRST:03d}.png"
        result=read(folder/"result.json")
        require(result["antiAliasing"]==AA[mode] and result["files"][shot.name]==digest(shot),"静帧校验失败")
        planes[mode]=luminance(shot)
    ref=planes["super"]
    edge=high_contrast(ref)
    def difference(frame):
        delta=np.abs(frame-ref)[edge]
        return {"meanAbsoluteLuma":float(delta.mean()),"p95":float(np.percentile(delta,95)),
                "rmse":float(np.sqrt(np.mean(delta**2)))}
    return {"frame":FIRST,"reference":"supersampling-2x-per-axis","highContrastPixels":int(edge.sum()),
            "single":difference(planes["single"]), "temporal":difference(planes["ear"])}


def run(folder, player, source, mode):
    folder.mkdir(parents=True)
    project,scene,samples=snapshot(folder,source,mode)
    cmd=list(map(str,[player,"--project",project/"project.azureproject","--resource-root",folder,
        "--save-root",folder/"save","--headless","--width",1920,"--height",1080,
        "--qa-camera","scene","--qa-light","scene","--set","runtime.maxFrameRate=0",
        "--fixed-frame-step","--capture-fps",60,"--smoke-frames",FIRST+samples+3,
        "--validation-script",folder/"steps.json","--validation-report",folder/"validation.json",
        "--runtime-report",folder/"runtime.json","--gpu-pass-timing","--gpu-timing-output",folder/"timing.json"]))
    original=inputs(player,project)
    write(folder/"inputs.json",dict(**original,source=project_inputs(source),command=cmd))
    env=dict(os.environ,PATH=str(player.parent)+os.pathsep+os.environ["PATH"])
    with (folder/"player.log").open("wb") as log:
        subprocess.run(cmd,cwd=folder,stdout=log,stderr=subprocess.STDOUT,check=True,env=env,timeout=95)
    text=(folder/"player.log").read_text(encoding="utf-8",errors="replace")
    require("Allocator after unload: buffers=0 images=0" in text and
            not any(t in text for t in ("VUID-","SYNC-HAZARD","Validation Error","VK_ERROR_DEVICE_LOST")),
            "图形资源或同步异常")
    require(original==inputs(player,project),"运行时或输入有变化")
    report=read(folder/"runtime.json")
    require(report["scene"]==scene and report["activeScripts"]==0 and
            not report["scriptErrors"] and not report["presentationErrors"],"静态场景异常")
    check=read(folder/"validation.json")
    require(check["passed"] and check["fixedFrameStep"] and check["renderSettings"]["antiAliasing"]==AA[mode],
            "固定时钟、抗锯齿模式或截图失败")
    rows=(folder/"timing.passes.jsonl").read_text(encoding="utf-8").splitlines()
    for i in range(FIRST,FIRST+samples):
        row=json.loads(rows[i-1])
        names=[p["name"] for p in row["passes"] if p["available"]]
        guides=[n for n in names if n.startswith("strands.guides.")]
        require(row["frame"]==i and len(guides)==(1 if mode=="swatch" else 3)
                and max(names.index(name) for name in guides)<names.index("strands.ribbons")
                <names.index("strands.resolve"),"毛发遍缺失或顺序异常")
        if AA[mode]==3:
            require(names.index("strands.resolve")<names.index("main-temporal-resolve"),"缺少时序重建")
        else:
            require("main-temporal-resolve" not in names,"对照组意外执行了时序重建")
    files=sorted((folder/"captures").glob("surface-*.png"))
    require(len(files)==samples,"缺少连续帧")
    result=dict(scene=scene,files={p.name:digest(p) for p in files},guides=guides,antiAliasing=AA[mode])
    if samples>1:
        result["temporal"]=flicker(files)
    write(folder/"result.json",result)
    print(scene,result.get("temporal",guides),flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--name",required=True)
    parser.add_argument("--modes",nargs="+",choices=AA,default=["swatch","ear"])
    parser.add_argument("--source",type=Path,default=SOURCE)
    parser.add_argument("--player",type=Path,default=ENGINE/"build/ninja-msvc-release/AzurePlayer.exe")
    args=parser.parse_args()
    task=args.run.resolve()
    require(task.parent==(ENGINE/"build/runs").resolve() and (task/"budget.json").is_file(),"请指定受管任务")
    base=(task/"stability"/args.name).resolve()
    require(base.parent==task/"stability","请使用独立目录名")
    reserve(task,240)
    for mode in args.modes:
        run(base/mode,args.player.resolve(),args.source.resolve(),mode)


if __name__=="__main__":
    main()
