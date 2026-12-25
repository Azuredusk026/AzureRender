"""通过原生暂停按钮、横移和日落对照核验观测站的动态光照。"""
import argparse
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image

from capture_variants import change, digest, ensure, project_inputs, read, replay, script, stage, write

WIDTH = 960
FRAMES = (12, 24, 36, 48, 60, 72, 84)
STOP, RESUME = 28, 64
CHART = {"west-flux": 0., "east-flux": .5}
CHART_FRAMES = (12, 24, 36, 72)
ORTHO_HEIGHT = 3.


def switch_script():
    """每个动作占一个呈现帧。暂停期间继续执行截图。"""
    checks = script(FRAMES)
    steps = checks["steps"]
    for frame in (STOP, RESUME):
        index = next(i for i, item in enumerate(steps)
                     if item["op"] == "wait-until" and item["equals"] > frame)
        steps[index:index] = [
            dict(op="wait-until", name="engine.frameCount", equals=frame-1, timeoutMs=30000),
            dict(op="input", domain="game-ui", event=dict(action="click", target="clock"))]
    return checks


def picture(folder, index):
    with Image.open(folder / "captures" / f"view-{index:04d}.png") as im:
        return np.asarray(im.convert("RGB"), dtype=np.int16)


def prepare(project, guide, *, offset=None, night=False, chart=False):
    path = project / "assets/underwater.azurelevel"
    level = read(path)
    if chart:
        # A moving school responds to the eye. Isolate the fixed receivers for this pair.
        change(level, "school")
    change(level, guide)
    components = {n["id"]: n["components"] for n in level["nodes"]}
    eye = components["camera"]
    if night:
        components["sky"]["azure.atmosphere"]["data"]["sunDirection"] = [0., -.6, -.8]
    if offset is None:
        # Change only the starting time of the production camera and lamp.
        lua = project / "assets/dive.lua"
        motion = lua.read_text(encoding="utf8")
        ensure(motion.count("local elapsed = -0.6")==1, "无法定位预热时段")
        lua.write_text(motion.replace("local elapsed = -0.6", "local elapsed = 13.8"), encoding="utf8")
        (project / "assets/clock.rml").write_text(
            '<rml><head><style>#clock {position:absolute; left:0; top:0; width:8px; height:8px;}'
            '</style></head><body><div id="clock" data-action="pause"></div></body></rml>', encoding="utf8")
        eye["azure.game-ui"] = dict(type="azure.game-ui", version=1, data=dict(asset="assets:/clock.rml"))
        write(project / "assets/clock.rml.azmeta",
              dict(schemaVersion=1, id="43aac167-42c3-48a6-8905-aa620f8224cf", dependencies=[], settings={}))
    else:
        eye.pop("azure.script")
        eye["azure.transform"]["data"].update(translation=[offset,-7.,5.5], rotation=[0,0,0])
        eye["azure.camera"]["data"]["fieldOfView"] = 60.
        if chart:
            eye["azure.transform"]["data"].update(translation=[offset,-6.2,2.47], rotation=[76.,0.,0.])
            eye["azure.camera"]["data"].update(orthographic=True, orthographicHeight=ORTHO_HEIGHT,
                                             nearPlane=.1, farPlane=25.)
            # Disable cascade-dependent shadow shifts. Keep both signs of the flux within the display range.
            components["ocean"]["azure.water-medium"]["data"].update(volumeShadows=False, causticStrength=.34)
    # Diagnostics measure light output before any grading, anti-aliasing or bloom.
    level["renderSettings"].update(antiAliasing=0, bloomEnabled=False, toneMapping=False,
                                   exposure=0., contrast=1., saturation=1.)
    write(path, level)


def verify_pause(folder):
    route = read(folder / "runtime.json")
    frames = route["routeFrames"]
    ensure(route["activeScripts"] == 2 and route["fixedSteps"] == len(frames)-1-(RESUME-STOP),
           "下潜与鱼群脚本数量或暂停步数有误")
    def pose(index):
        v = frames[index]
        return (v["camera"], v["target"], v["viewFovRadians"])
    ensure(all(pose(i) == pose(48) for i in range(STOP+2, RESUME-1)), "暂停时镜头漂移")
    ensure(pose(12) != pose(24) and pose(72) != pose(84) and pose(48) != pose(72), "相机没有继续播放")
    ensure(all(frames[i]["animations"] == frames[48]["animations"] for i in range(STOP+2, RESUME-1)),
           "暂停后海草或鱼群的动画仍在推进")
    ensure(len(frames[48]["animations"]) == 19 and frames[72]["animations"] != frames[48]["animations"],
           "恢复后鱼群或海草的动画时钟未推进")
    images = {i: picture(folder, i)[10:] for i in FRAMES}
    counts = [int(np.count_nonzero((images[i]!=images[j]).any(axis=2))) for i,j in zip(FRAMES,FRAMES[1:])]
    ensure(counts[2:4] == [0,0], f"暂停后画面仍在变化 {counts}")
    ensure(min(counts[0],counts[-1]) >= 20, f"播放时诊断画面无变化 {counts}")
    return dict(fixedSteps=route["fixedSteps"], changed=counts)


def parallax(left, right):
    """逐行匹配孤立亮点。向右移相机后，近处的像点向左移动更多。"""
    def points(image):
        y = image.max(axis=2)
        centres = y > 14
        for dy in (-1,0,1):
            for dx in (-1,0,1):
                if dy or dx:
                    centres &= y > np.roll(y,(dy,dx),(0,1))
        return np.argwhere(centres)
    start, end = points(left), points(right)
    shifts = []
    reverse = 0
    focal = .5*left.shape[0]/math.tan(math.radians(30))
    for y,x in start:
        drift = x-end[np.abs(end[:,0]-y)<=1,1]
        # Count a pair only if there is exactly one possible correspondence.
        possible = drift[(abs(drift) >= .16*focal/9.-1) & (abs(drift) < .16*focal/.5)]
        if len(possible)==1:
            if possible[0] > 0:
                shifts.append(int(possible[0]))
            else:
                reverse += 1
    ensure(len(shifts) >= 18 and len(shifts) >= 3*reverse, f"海雪未随相机反向平移 {len(shifts)} / {reverse}")
    lo, hi = np.quantile(shifts, [.1,.9])
    ensure(hi > 1.45*lo, "远近颗粒未呈现深度视差")
    return dict(forward=len(shifts), reversed=reverse, p10=float(lo), p90=float(hi))


def check_shift(left, right):
    """正交镜头右移半米。世界坐标固定的光斑应在屏幕上向左移动相应的像素数。"""
    ensure(left.shape == right.shape and left.ndim == 3, "横移对照尺寸有误")
    step = (CHART["east-flux"]-CHART["west-flux"])*left.shape[0]/ORTHO_HEIGHT
    shift = round(step)
    ensure(shift >= 4 and math.isclose(shift, step) and shift+16 < left.shape[1], "需要整数像素的横移距离")
    a, b = left.astype(np.int16), right.astype(np.int16)
    diff = abs(a[6:-6,shift+6:-6]-b[6:-6,6:-shift-6]).max(axis=2)
    aligned = float(diff.mean())
    changed = float(abs(a-b).mean())
    p99 = float(np.quantile(diff, .99))
    ensure(changed > 2. and aligned < .5 and p99 <= 3.,
           f"焦散与海床错位，校正前 {changed:.4f}，校正后 {aligned:.4f}，P99 {p99:.1f}")
    return dict(shift=shift, aligned=aligned, unaligned=changed, p99=p99, maximum=int(diff.max()))


def samples(case):
    if case in CHART:
        return CHART_FRAMES
    return FRAMES if case.startswith("pause-") else (12,24)


def record(run, folder, player, case):
    pause = case.startswith("pause-")
    guide = case.split("-")[-1]
    frames = samples(case)
    target = folder / case
    project, source = stage(run,target,frames)
    offset = None if pause else .16 if case.startswith("right-") else 0.
    offset = CHART.get(case, offset)
    prepare(project, guide, offset=offset, night=case.startswith("night-"), chart=case in CHART)
    result = replay(target,player,source,frames,WIDTH,switch_script() if pause else script(frames))
    if case in CHART:
        ensure(result["activeScripts"]==0 and result["fixedSteps"]==frames[-1]+2, "俯视机位时钟异常")
        pitch = math.radians(76.)
        for step in result["routeFrames"]:
            ensure(np.allclose(step["camera"], [offset,-6.2,2.47]) and
                   np.allclose(np.subtract(step["target"], step["camera"]), [0.,-math.sin(pitch),-math.cos(pitch)]),
                   "俯视投影机位错误")
    elif not pause:
        ensure(result["activeScripts"]==1 and result["fixedSteps"]==frames[-1]+2, "静态机位步数有误")
        for step in result["routeFrames"]:
            ensure(np.allclose(step["camera"], [offset,-7.,5.5]) and
                   np.allclose(np.subtract(step["target"],step["camera"]),[0.,0.,-1.]), "横移机位错误")


CASES = ("pause-flux","pause-particles","left-particles","right-particles","day-flux","night-flux","night-particles", *CHART)


def review(folder):
    first = read(folder / CASES[0] / "inputs.json")
    for case in CASES:
        target = folder / case
        data = read(target / "inputs.json")
        ensure(all(first[k] == data[k] for k in ("player","source","shaders","width")), "不同批次的程序或资源输入不一致")
        ensure(read(target / "validation.json")["passed"], "回放异常")
        ensure(data["project"] == project_inputs(target / "project"), "对照工程输入变化")
        hashes = read(target / "checksums.json")
        indices = samples(case)
        ensure(hashes == {f"view-{i:04d}.png": digest(target / "captures" / f"view-{i:04d}.png")
                          for i in indices}, "实拍文件变化")
    result = {name:verify_pause(folder / name) for name in CASES[:2]}
    result["parallax"] = parallax(picture(folder / "left-particles",24), picture(folder / "right-particles",24))
    for name in CASES[4:]:
        if name in CHART:
            continue
        a, b = (picture(folder / name,i) for i in (12,24))
        count = int(np.count_nonzero((a!=b).any(axis=2)))
        result[name] = dict(maximum=int(b.max()), changed=count)
        if name=="night-flux":
            ensure(not a.any() and not b.any(), "日落后仍有太阳焦散")
        else:
            ensure(count > 100 and b.max()>10, "固定机位下波面或粒子没有移动")
    west, east = (folder / case for case in CHART)
    result["registration"] = {step: check_shift(picture(west,step), picture(east,step)) for step in CHART_FRAMES}
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--player", type=Path)
    parser.add_argument("--name",default="motion")
    parser.add_argument("--cases",choices=CASES,nargs="+")
    parser.add_argument("--review", action="store_true")
    args = parser.parse_args()
    ensure(args.name and args.name not in (".","..") and Path(args.name).name == args.name, "任务目录名无效")
    run = args.run.resolve()
    folder = run / args.name
    if not args.review:
        if not args.player:
            parser.error("采集需要 --player")
        for case in args.cases or CASES:
            record(run,folder,args.player.resolve(),case)
        if args.cases:
            return
    result = review(folder)
    write(folder / "measurements.json",result)
    print(json.dumps(result,indent=2))


if __name__ == "__main__":
    main()
