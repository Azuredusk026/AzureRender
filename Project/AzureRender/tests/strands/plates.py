"""通过 Player 的正式按键与指针通路，在指定帧采集同机位图层和交互证据。"""
from pathlib import Path
import argparse
import json
import os
import shutil
import subprocess

from reel import ENGINE, SOURCE, inputs, project_inputs, require, reserve, write, digest
from replay_plan import script

PASSES = {"final":"release", "mesh":"roots", "guides":"guides", "base":"base", "matte":"matte", "tangent":"tangent"}
SHOTS = {32:"wide", 94:"portrait", 186:"ear"}


def route(mode):
    if mode in PASSES:
        return [(1, "hide"), (4, PASSES[mode]), (36, "portrait"), (122, "macro")], SHOTS, {}
    if mode == "film":
        return [(6, "play")], {i+6:f"take-{i:04d}" for i in range(6, 1440, 36)}, {}
    if mode == "detail":
        keys=[(1,"hide"),(36,"portrait"),(153,"macro"),(326,"gust"),
              (397,"gust"),(400,"tail"),(475,"reset"),(540,"density"),(570,"density")]
        pointer={76:dict(action="pointer",x=.385,y=.32,down=True),
                 93:dict(action="pointer",x=.575,y=.34,down=True),
                 105:dict(action="pointer",x=.575,y=.34,down=False),
                 493:dict(action="pointer",x=.08,y=.72,down=True),
                 519:dict(action="pointer",x=.08,y=.72,down=False)}
        shots={32:"wide",73:"portrait",88:"press",99:"squint",107:"lift",140:"return",
               384:"gust",461:"tail",512:"miss",565:"high",596:"low"}
        shots.update({i:f"ear-{i:03d}" for i in range(210,326,16)})
        return keys,shots,pointer
    if mode == "motion":
        # Start over the backdrop, drag across the face, then inspect the two
        # non-default dyes and a forced orbit from the foreground.
        keys=[(1,"hide"),(75,"reset"),(128,"coat"),(165,"coat"),(206,"reset"),(305,"reset")]
        shots={25:"start",66:"backdrop",115:"reset",159:"sunset",198:"honey",242:"front",
               296:"forced",346:"settled"}
        pointer={}
        for i,(x,y) in enumerate(((.067,.313),(.24,.335),(.47,.38),(.581,.395))):
            pointer[29+6*i]=dict(action="pointer",x=x,y=y,down=True)
        pointer[53]=dict(action="pointer",x=.581,y=.395,down=False)
        pointer[253]=dict(action="pointer",x=.43,y=.31,down=True)
        pointer[262]=dict(action="pointer",x=.69,y=.47,down=True)
        pointer[278]=dict(action="pointer",x=.69,y=.47,down=False)
        return keys,shots,pointer
    if mode == "ui":
        return [(43, "hide"), (80, "hide"), (93, "spin")], {
            7:"intro", 17:"controls", 28:"wind", 39:"dye", 54:"touch", 74:"lift", 90:"visible", 150:"orbit"}, {
            10:dict(action="click",target="help"), 20:dict(action="click",target="help"),
            23:dict(action="click",target="wind"), 33:dict(action="click",target="dye"),
            47:dict(action="pointer",x=.41,y=.34,down=True),
            52:dict(action="pointer",x=.52,y=.37,down=True),
            59:dict(action="pointer",x=.52,y=.37,down=False)}
    if mode in ("pet", "air", "control"):
        return [(1,"hide"), (4,"guides"), (33, "gust" if mode == "air" else "guides")], {
            28:"before", 44:"during", 120:"after"}, {
            33:dict(action="pointer",x=.43,y=.345,down=mode=="pet"),
            48:dict(action="pointer",x=.43,y=.345,down=False)}
    raise ValueError(mode)


def frames(folder, player, source, mode, width=1920, scale=1):
    project = folder / "project"
    shutil.copytree(source / "assets",project / "assets")
    shutil.copyfile(source / "project.azureproject",project / "project.azureproject")
    config = json.loads((project / "project.azureproject").read_bytes())
    keys, shots, pointer = route(mode)
    actions = [dict(frame=0,action="focus",focused=True)]
    for frame, name in keys:
        key = config["runtime"]["input"][name][0]
        actions.extend(dict(frame=frame+j,action="key",key=key,down=j==0) for j in range(2))
    if mode=="motion":
        shift=config["runtime"]["input"]["orbit-drag"][0]
        actions.extend(dict(frame=frame,action="key",key=shift,down=pressed)
                       for frame,pressed in [(247,True),(281,False)])
        actions.sort(key=lambda action: action["frame"])
    write(folder / "actions.json",dict(schemaVersion=1,actions=actions))
    height = width*9//16
    write(folder / "steps.json",script(shots,pointer,width,height))
    cmd = list(map(str, [player, "--project",project / "project.azureproject","--headless",
        "--resource-root",folder,"--save-root",folder / "save","--qa-camera","scene","--qa-light","scene",
        "--game-actions",folder / "actions.json","--width",width,"--height",height,
        "--game-ui-scale",scale,"--set","runtime.maxFrameRate=0","--fixed-frame-step","--capture-fps",60,
        "--smoke-frames",max(shots)+3,"--validation-script",folder / "steps.json",
        "--validation-report",folder / "validation.json","--runtime-report",folder / "runtime.json",
        "--render-graph-output",folder / "graph.json"]))
    if mode in PASSES:
        cmd += ["--gpu-pass-timing","--gpu-timing-output",str(folder/"timing.json")]
    snapshot = inputs(player,project)
    write(folder / "inputs.json",dict(**snapshot,command=cmd, shots=shots))
    env = dict(os.environ, PATH=str(player.parent)+os.pathsep+os.environ["PATH"])
    with (folder / "player.log").open("wb") as log:
        subprocess.run(cmd,cwd=folder,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=115)
    log = (folder / "player.log").read_text(encoding="utf-8",errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and
            not any(e in log for e in ("VUID-","SYNC-HAZARD","Validation Error","VK_ERROR_DEVICE_LOST")),
            "渲染或资源回收异常")
    report = json.loads((folder / "runtime.json").read_bytes())
    require(report["scene"]=="ember-grove" and not report["scriptErrors"] and not report["presentationErrors"],
            "工程运行异常")
    require(json.loads((folder / "validation.json").read_bytes())["passed"],"截图或指针动作失败")
    require(report["replayedActions"]==len(actions),"按键回放不完整")
    if mode in PASSES:
        check_shot_passes(folder, mode)
    require(snapshot==inputs(player,project) and snapshot["project"]==project_inputs(source),"采集期间输入变化")
    evidence = {name:digest(folder / "captures" / f"{name}.png") for name in shots.values()}
    require(len(set(evidence.values()))==len(shots), "存在相同机位截图")
    write(folder / "pictures.json",evidence)
    print(mode,len(evidence),"Player screenshots",flush=True)
    return evidence


def check_shot_passes(folder, mode):
    # The graph report describes startup. The mode changes after the fourth
    # frame, so examine the per-frame GPU trace at all three actual shots.
    rows=(folder/"timing.passes.jsonl").read_text(encoding="utf-8").splitlines()
    for frame in SHOTS:
        row=json.loads(rows[frame-1])
        require(row["frame"]==frame,"帧次序不符")
        names=[p["name"] for p in row["passes"] if p["available"]]
        if mode=="mesh":
            require(not any(n.startswith("strands.") for n in names), "底模仍有毛发遍")
        else:
            draw=names.index("strands.ribbons")
            require(all(names.index("strands.guides."+node)<draw for node in ("body","tail","mask"))
                    and draw<names.index("strands.resolve")<names.index("main-temporal-resolve"),
                    "合成顺序异常")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run",type=Path,required=True)
    parser.add_argument("--name",required=True)
    parser.add_argument("--modes",nargs="+",choices=[*PASSES,"film","detail","motion","ui","pet","control","air"],default=list(PASSES))
    parser.add_argument("--player",type=Path,default=ENGINE / "build/ninja-msvc-release/AzurePlayer.exe")
    parser.add_argument("--source",type=Path,default=SOURCE)
    parser.add_argument("--width",type=int,choices=[960,1280,1600,1920],default=1920)
    parser.add_argument("--scale",type=float,default=1)
    args=parser.parse_args()
    run=args.run.resolve()
    require(run.parent==(ENGINE/"build/runs").resolve() and (run/"budget.json").is_file(),"请指定受管任务")
    base=(run/"plates"/args.name).resolve()
    require(base.parent==run/"plates","请使用独立目录名")
    reserve(run,64+sum(8+9*len(route(m)[1]) for m in args.modes))
    for mode in args.modes:
        folder=base/mode
        folder.mkdir(parents=True)
        frames(folder,args.player.resolve(),args.source.resolve(),mode,args.width,args.scale)


if __name__=="__main__":
    main()
