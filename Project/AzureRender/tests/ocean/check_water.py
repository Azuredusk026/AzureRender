"""从原生 Player 截图核对界面走向与三个标板处的 RGB 透射。"""
import argparse
from itertools import groupby
import json
import math
from pathlib import Path

import numpy as np
from PIL import Image


def ensure(condition, reason):
    if not condition:
        raise ValueError(reason)


def sequence(folder, diagnostic):
    data = json.loads((folder / "frames/capture_manifest.json").read_bytes())
    runtime = json.loads((folder / "runtime.json").read_bytes())
    scene = json.loads((folder / "project/assets/underwater.azurelevel").read_bytes())
    node = next(n for n in scene["nodes"] if n["id"] == "ocean")
    water = node["components"]["azure.water-medium"]["data"]
    ensure(water.get("diagnostic") == diagnostic and water.get("enabled", True), "诊断视图不符")
    ensure(runtime["scene"] == scene["id"] and not runtime["scriptErrors"], "播放关卡或脚本不符")
    images = sorted((folder / "frames").glob("frame_*.png"))
    count = data["capturedFrames"]
    ensure(count == data["renderedFrames"] == len(images) == len(runtime["routeFrames"]) and count > 0,
           "缺少相机记录或实拍帧")
    ensure(all(p.name == f"frame_{i:06d}.png" for i, p in enumerate(images)), "帧号中断")
    ensure(data["qaCamera"] == "scene" and data["qaLight"] == "scene" and not data["hudEnabled"],
           "复拍需要场景相机、场景光照和隐藏界面")
    return data, runtime["routeFrames"], images, water


def linear(value):
    value = np.asarray(value, dtype=float) / 255
    return np.where(value <= .04045, value/12.92, ((value+.055)/1.055)**2.4)


def marker_extinction(water, profile):
    """标板只包含均匀介质，默认介质与观测站独立校准。"""
    keys = ("absorptionPerMeter", "scatteringPerMeter")
    if profile == "markers":
        ensure(all(k not in water for k in keys), "默认标板中混入了工程参数")
        return np.array([.28, .10, .055])
    ensure(profile == "lagoon" and all(k in water for k in keys), "浅海标板缺少工程光学参数")
    layers = np.asarray([water[k] for k in keys], dtype=float)
    ensure(layers.shape == (2, 3) and np.isfinite(layers).all() and np.all(layers >= 0),
           "消光系数需要非负的有限 RGB 分量")
    return layers.sum(axis=0)


def markers(folder, profile="markers"):
    data, route, images, water = sequence(folder, 3)
    extinction = marker_extinction(water, profile)
    grade = data["gradeSettings"]
    ensure(not grade["toneMappingEnabled"] and not grade["lut"]["asset"] and grade["exposureEv"] == 0
           and grade["saturation"] == grade["contrast"] == 1 and grade["tint"] == [1]*3
           and not data["bloomSettings"]["enabled"] and data["antiAliasing"] == 0,
           "校准需要关闭色调映射、辉光、调色和抗锯齿")
    # The capture manifest records the final projection after applying the QA pose.
    ensure(all(np.allclose(f["camera"], [12, -10, 5]) and
               np.allclose(f["target"], [12, -10, -1]) for f in route)
           and data["cameraLens"]["projection"] == "perspective"
           and math.isclose(data["cameraLens"]["verticalFovRadians"], math.radians(48), abs_tol=1e-5),
           "校准机位不符")
    with Image.open(images[-1]) as image:
        rgb = np.asarray(image)[:, :, :3]
    h, w = rgb.shape[:2]
    result = []
    for degrees, distance in zip((-20, 0, 20), (2, 7, 15)):
        x = round(w*.5 + h*.5*math.tan(math.radians(degrees))/math.tan(math.radians(24)))
        y = h//2
        raw = np.median(rgb[y-2:y+2, x-2:x+2], axis=(0, 1))
        measured = linear(raw)
        expected = np.exp(-extinction*distance)
        error = float(np.max(np.abs(measured-expected)))
        ensure(error <= .01, f"{distance} 米标板误差 {error} 超限，读数为 {measured}")
        if profile == "markers":
            ensure(distance < 15 or measured[0] < .02, "默认介质 15 米处红通道超过 2%")
        else:
            ensure(distance < 15 or .07 < measured[0] < .09, "浅海 15 米处红通道应在 7% 至 9% 之间")
        result.append(dict(metres=distance, pixel=[x, y], raw=raw.tolist(), linear=measured.tolist(),
                           expected=expected.tolist(), error=error, extinction=extinction.tolist()))
    return result


def crossing(folder, mode):
    data, route, images, _ = sequence(folder, 2)
    ensure(data["fps"] == 60 and len(images) >= 480, "需要至少八秒的 60 Hz 回放")
    cover, changed, speckles = [], [], []
    prior = None
    for file in images:
        with Image.open(file) as image:
            rgb = np.asarray(image)
            wet = rgb[:, :, 2] > rgb[:, :, 0].astype(np.int16) + 32
        cover.append(float(wet.mean()))
        core = wet[1:-1, 1:-1]
        isolated = ((core != wet[1:-1, :-2]) & (core != wet[1:-1, 2:]) &
                    (core != wet[:-2, 1:-1]) & (core != wet[2:, 1:-1]))
        speckles.append(int(isolated.sum()))
        if prior is not None:
            changed.append(float(np.mean(prior != wet)))
        prior = wet
    ensure(max(changed) < .5, f"{mode} 浸没区域突变，帧号 {int(np.argmax(changed))+1}")
    transitions = [i for i in range(1, len(cover)) if (cover[i-1] > .5) != (cover[i] > .5)]
    ensure(0 < len(transitions) and min(cover) < .02 and max(cover) > .98, f"{mode} 未穿过水面")
    if mode == "wave":
        positions = np.asarray([f["camera"] for f in route])
        targets = np.asarray([f["target"] for f in route])
        ensure(np.ptp(positions, axis=0).max() < 1e-5 and np.ptp(targets, axis=0).max() < 1e-5,
               "越浪机位发生移动")
        ensure(len(transitions) >= 2, "未覆盖完整越浪")
    else:
        rising = mode == "rise"
        ensure((cover[0] > .98 and cover[-1] < .02) if rising else
               (cover[0] < .02 and cover[-1] > .98), "首尾浸没方向不符")
        ensure(not any(speckles[:120]+speckles[-120:]), f"{mode} 的全干或全湿时段有孤立反向像素")
    ensure(not any(n for n, fraction in zip(speckles, cover) if fraction < .02 or fraction > .98),
           f"{mode} 在水线过镜区间外出现孤立反向像素")
    intervals = []
    for mixed, rows in groupby(range(len(cover)), lambda i: .02 < cover[i] < .98):
        if mixed:
            ids = list(rows)
            intervals.append([ids[0], ids[-1]])
    if mode == "down":
        ensure(len(transitions) == 1 and len(intervals) == 1 and intervals[0][1]-intervals[0][0] < 18,
               f"下潜在浪面往返或水线停留超过 0.3 秒，过镜帧 {intervals}")
    return dict(mode=mode, frames=len(cover), crossings=transitions, mixedFrames=intervals,
                maximumChanged=max(changed), worstFrame=int(np.argmax(changed))+1,
                firstTwoSecondsIsolated=sum(speckles[:120]), lastTwoSecondsIsolated=sum(speckles[-120:]))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["markers", "lagoon", "down", "rise", "wave"])
    parser.add_argument("folder", type=Path)
    args = parser.parse_args()
    report = markers(args.folder, args.mode) if args.mode in ("markers", "lagoon") else crossing(args.folder, args.mode)
    print(json.dumps(report, indent=2, ensure_ascii=False))
