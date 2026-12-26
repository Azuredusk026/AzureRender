"""一次运行 Player，以原生 PNG 顺序采集和编码《浮标下的观测站》。"""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
import math
from pathlib import Path
import shutil

from ocean_showcase import ENGINE, Shot, check_capture, digest, encode_options, ffmpeg, project_inputs, reserve
from stream_capture import PRODUCER_RATE, pipe_command, record, require, write

DIVE = Shot("underwater", "OceanCloudsMesh", 0, 1440, 36, fps=60)
LEVEL = "assets:/underwater.azurelevel"
KEYS = (36, 150, 243, 273, 277, 281, 325, 420, 528, 642, 800, 876, 934, 1014, 1086, 1140,
        1164, 1210, 1300, 1390, 1474, 1475)


def read(path):
    return json.loads(path.read_bytes())


def prepare(root, source):
    """复制原始资产。只有副本的启动关卡不同。"""
    manifest = read(source / "project.azureproject")
    require(manifest["startupScene"]=="assets:/ocean.azurelevel", "水上启动关卡已改变")
    manifest["startupScene"] = LEVEL
    project = root / "project"
    shutil.copytree(source / "assets", project / "assets")
    write(project / "project.azureproject", manifest)
    write(root / "focus.json", dict(schemaVersion=1, actions=[dict(frame=0, action="focus", focused=True)]))
    return project


def inputs(player, project, source):
    shaders = player.parent / "shaders"
    require((shaders / "water_resolve.frag.spv").is_file(), "未找到 Player 对应的水体着色器")
    return dict(player=digest(player), project=project_inputs(project), source=project_inputs(source),
                shaders={p.name:digest(p) for p in sorted(shaders.glob("*.spv"))},
                libraries={p.name:digest(p) for p in sorted(player.parent.glob("*.dll"))})


def command(player, root, count, *, producer_rate=PRODUCER_RATE):
    require(type(producer_rate) is int and 1 <= producer_rate <= PRODUCER_RATE,
            f"原图输出限速须为 1 到 {PRODUCER_RATE} 之间的整数")
    return list(map(str, [
        player, "--project", root / "project/project.azureproject", "--headless", "--resource-root", root,
        "--save-root", root / "save", "--runtime-report", root / "runtime.json",
        "--width", 1920, "--height", 1080, "--set", f"runtime.maxFrameRate={producer_rate}",
        "--qa-camera", "scene", "--qa-light", "scene", "--fixed-frame-step", "--capture-fps", 60,
        "--game-actions", root / "focus.json", "--capture-dir", root / "frames", "--capture-frames", count]))


def encoder(movie, shot):
    return pipe_command(ffmpeg(), movie, shot.fps, encode_options(shot, bt709=True))


FISH = frozenset(f"fusilier-{index:02d}" for index in range(1, 19))
PLANTS = frozenset({"meadow"})
ACTORS = FISH | PLANTS
HIDDEN = {"school": FISH, "meadow": PLANTS}


def animation_records(row, names):
    records = row.get("animations", [])
    by_node = {record["node"]: record for record in records}
    require(len(records) == len(by_node) and by_node.keys() == names, "动画节点缺失、重复或多出")
    return by_node


def match_route(reference, observed, mode):
    """对照只允许消去指定的动画节点。剩余采样按节点名逐项比较。"""
    require(len(reference) == len(observed) > 0, f"{mode} 路线长度不一致")
    if mode not in HIDDEN:
        require(reference == observed, f"{mode} 帧记录不一致")
        return
    kept = ACTORS - HIDDEN[mode]
    for index, (expected, actual) in enumerate(zip(reference, observed)):
        source = animation_records(expected, ACTORS)
        result = animation_records(actual, kept)
        require(result == {key: source[key] for key in kept}
                and expected == dict(actual, animations=expected["animations"]),
                f"{mode} 第 {index} 帧超出对照范围")


def check_clocks(rows, rate):
    """下潜相机、海草和黄尾鱼共用一个模拟时钟。逐节点检验初始相位和推进量。"""
    first = animation_records(rows[0], ACTORS)
    require(len({first[key]["time"] for key in FISH}) == len(FISH), "鱼群初始相位同步")
    for index, row in enumerate(rows):
        for name, record in animation_records(row, ACTORS).items():
            require(record["clip"] == 0 and math.isfinite(record["time"])
                    and abs(record["time"] - first[name]["time"] - index / rate) < .0001,
                    f"{name} 在第 {index} 帧的动画时钟不一致")


def trajectory(report, shot):
    count = shot.frames+shot.warmup
    rows = report["routeFrames"]
    require(report["scene"]=="ocean-observatory" and report["fixedSteps"]==count-1
            and report["activeScripts"]==2 and not report["scriptErrors"] and not report["presentationErrors"]
            and report["replayedActions"]==1 and not report["replayDelayedFrames"]
            and len(rows)==count, "运行时未完整执行下潜航线")
    scaling = report["sceneUpscaling"]
    require(scaling["path"]=="native" and not scaling["enabled"] and scaling["scalePercent"]==100
            and (scaling["renderWidth"],scaling["renderHeight"])==(1920,1080), "不是原生场景分辨率")
    for i,row in enumerate(rows,1):
        require(row["frame"]==i and row["levelReference"]==LEVEL and row["levelRevision"]==rows[0]["levelRevision"]
                and not row["loadError"]
                and not row["loading"] and not row["scriptErrors"] and not row["presentationErrors"],
                f"关卡或帧号异常 {i}")
        eye, target = row["camera"], row["target"]
        require(len(eye)==len(target)==3 and all(math.isfinite(v) for v in (*eye,*target))
                and 0<row["viewFovRadians"]<math.pi and math.dist(eye,target)>.01, f"镜头无效 {i}")
    check_clocks(rows, shot.fps)
    views = rows[shot.warmup:]
    speed = [math.dist(a["camera"],b["camera"]) for a,b in zip(views,views[1:])]
    heights = [row["camera"][1] for row in views]
    require(min(heights)>-12 and max(heights)<4 and max(speed)<.15, "相机跳变或穿出场景")
    if shot==DIVE:
        require(heights[0]>1.8 and min(heights)<-9 and -9<heights[-1]<-8 and
                views[-1]["target"][1]-heights[-1]>.8, "未从水上下潜至观测站并仰视")
        require(len(set(tuple(v["camera"]) for v in views))>=1435, "航线停滞")
    return dict(samples=len(views), maxStep=max(speed), startHeight=heights[0], endHeight=heights[-1],
                minimumHeight=min(heights), digest=sha256(json.dumps(views,separators=(",",":")).encode()).hexdigest())


def record_take(root, shot, player, movie, initial, samples, *, producer_rate=PRODUCER_RATE):
    """在已核对的独立工程录制原生连续片段，保留抽查原图与完整逐帧摘要。"""
    require(not movie.exists(), "影片输出已存在")
    cmd = command(player, root, shot.frames+shot.warmup, producer_rate=producer_rate)
    pipe = encoder(movie,shot)
    write(root/"inputs.json", initial)
    write(root/"commands.json",dict(player=cmd,encoder=pipe,writers=4,png="store"))
    keys = record(root, shot, cmd, pipe, samples)
    log = (root/"player.log").read_text(encoding="utf8",errors="replace")
    require("PNG sequence compression: store" in log and "Allocator after unload: buffers=0 images=0" in log and
            not any(s in log for s in ("VUID-","SYNC-HAZARD","Validation Error","VK_ERROR_DEVICE_LOST")),
            "渲染或资源回收异常")
    manifest = read(root/"frames/capture_manifest.json")
    check_capture(shot, manifest)
    require(manifest["qaLight"]=="scene" and manifest["objectShadowPages"]==1, "灯光或投影输入变化")
    return keys


def capture(run, name, player, pilot=False, *, phase="all", producer_rate=PRODUCER_RATE):
    """允许分开准备、录制与检查。录制始终使用一次完整的 Player 会话。"""
    require(name and name not in (".","..") and Path(name).name==name, "任务目录名无效")
    require(phase in ("all", "prepare", "record", "verify"), "无效的采集步骤")
    reserve(run, 8 if phase=="verify" else 780)
    shot = Shot("pilot", DIVE.project,0,120,36,fps=60) if pilot else DIVE
    source = ENGINE / "projects" / shot.project
    output = run / name
    root = output / shot.name
    project = root / "project"
    movie = output/(shot.name+".mp4")
    prepared = root/"prepared.json"
    take = root/"take.json"
    if phase in ("all", "prepare"):
        root.mkdir(parents=True)
        prepare(root,source)
    else:
        require(prepared.is_file(), "缺少准备记录，先执行 --phase prepare")
        if phase == "verify":
            require(take.is_file(), "录制未完成，请核对录制日志。中断后用新的 --name 重新准备和录制。")
    initial = inputs(player,project,source)
    require(all(v==initial["project"].get(k) for k,v in initial["source"].items()
                if k!="project.azureproject"), "隔离工程资产有变化")
    if phase in ("all", "prepare"):
        write(prepared, initial)
    else:
        require(initial==read(prepared), "工程、Player 或着色器与准备记录不同")
    if phase=="prepare":
        return

    def evidence():
        files = (movie, root/"inputs.json", root/"commands.json", root/"runtime.json",
                 root/"png-sha256.json", root/"frames/capture_manifest.json")
        return {p.relative_to(output).as_posix():digest(p) for p in files}

    if phase in ("all", "record"):
        keys = record_take(root, shot, player, movie, initial, KEYS, producer_rate=producer_rate)
        write(take, dict(keys=keys, files=evidence()))
        if phase=="record":
            return
        require(initial==inputs(player,project,source), "拍摄期间工程或程序发生变化")
    else:
        saved = read(take)
        require(read(root/"inputs.json")==initial and saved["files"]==evidence(), "录像或采集记录已变化")
        keys = saved["keys"]
    track = trajectory(read(root/"runtime.json"),shot)
    proof = dict(fps=60,warmup=shot.warmup,frames=shot.frames,keys=keys,inputs=initial,trajectory=track,
                 pictures=digest(root/"png-sha256.json"),runtime=digest(root/"runtime.json"),
                 manifest=digest(root/"frames/capture_manifest.json"),sha256=digest(movie))
    write(output/(shot.name+".json"),proof)
    print(movie,proof["sha256"],movie.stat().st_size,track)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--name",default="film")
    parser.add_argument("--player", required=True,type=Path)
    parser.add_argument("--pilot",action="store_true",help="仅取 120 帧测试编码吞吐")
    parser.add_argument("--phase", choices=("all","prepare","record","verify"), default="all",
                        help="连续执行，或分开准备工程、录制和核对输入")
    parser.add_argument("--producer-rate", type=int, default=PRODUCER_RATE, choices=range(1, PRODUCER_RATE+1),
                        help="原图输出速率上限，模拟步长和编码帧率均保持每秒 60 帧")
    args = parser.parse_args()
    capture(args.run.resolve(),args.name,args.player.resolve(),args.pilot,
            phase=args.phase, producer_rate=args.producer_rate)
