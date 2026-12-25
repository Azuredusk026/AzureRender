"""从播放器原始记录复算海天短测的 1080p 帧预算和长帧通道成本。"""

import argparse
import csv
from hashlib import sha256
import json
import math
from pathlib import Path, PureWindowsPath
from statistics import mean, quantiles
import sys


FRAMES = 600
WARMUP = 120
GPU_LIMIT_MS = {"OceanClouds": 8, "OceanCloudsMesh": 8, "OceanCoast": 10, "Observatory": 10}
PASS_COUNTS = {"OceanClouds": 22, "OceanCloudsMesh": 26, "OceanCoast": 26, "Observatory": 33}
SCENE_MODELS = {
    "OceanClouds": "test_model.gltf",
    "OceanCloudsMesh": "navigation-buoy.gltf",
    "OceanCoast": "shore.gltf",
    "Observatory": "navigation-buoy.gltf",
}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def duration(value, *, allow_zero=False):
    require(type(value) in (int, float) and math.isfinite(value)
            and (value >= 0 if allow_zero else value > 0), f"无效耗时 {value!r}")
    return value


def p95(samples):
    return quantiles(samples, n=100, method="inclusive")[94]


def solar_frames(scene, rows):
    """按 SolarImage.hpp 复算无横滚相机的太阳投影。只在圆盘与画幅相交时有衍射通道。"""
    skies = [n["components"]["azure.atmosphere"]["data"] for n in scene["nodes"]
             if "azure.atmosphere" in n.get("components", {})]
    require(len(skies) == 1, "观测站须提供唯一的大气光源")
    sun = skies[0]["sunDirection"]
    radius = math.radians(skies[0]["sunDiskRadiusDegrees"])
    require(len(sun) == 3 and math.isclose(math.hypot(*sun), 1., abs_tol=.0001)
            and 0. < radius < math.pi*.5, "太阳方向或半径无效")
    active = set()
    for row in rows:
        forward = [b-a for a, b in zip(row["camera"], row["target"])]
        length = math.hypot(*forward)
        x, y, z = (v/length for v in forward)
        span = math.hypot(x, z)
        require(span > .0001, "无法从竖直视线复算相机方向")
        sx, sy, sz = sun
        depth = x*sx + y*sy + z*sz
        if depth <= .001 or sy < -radius:
            continue
        right = (x*sz-z*sx)/span
        up = (sy-y*depth)/span
        scale = 540./math.tan(.5*row["viewFovRadians"])/depth
        edge = min(960.-abs(right)*scale, 540.-abs(up)*scale)
        if edge + max(.75, math.tan(radius)*scale) > 0.:
            active.add(row["frame"])
    return active


def profile_costs(lines, summary, scene, tail, solar=()):
    require(len(lines) == FRAMES, "分通道记录帧数不完整")
    samples = {}
    counts = {}
    flare = "atmosphere.solar-diffraction"
    # 每个位置对应一个计分帧，未启用的帧对整帧成本贡献为零。
    diffraction = [0.] * (FRAMES-WARMUP)
    required = {"ocean.projected-grid", "clouds.ray-march"}
    if scene == "OceanCoast":
        required.add("ocean.shore-transport")
    elif scene == "Observatory":
        required.remove("ocean.projected-grid")
        required.update({"ocean.lens-side", "ocean.two-sided-interface", "water.path", "water.caustics",
                         "water.single-scatter", "water.wide-glow", "water.resolve", "water.snow",
                         "object-shadow-atlas"})
    for number, line in enumerate(lines, 1):
        frame = json.loads(line)
        require(frame["frame"] == number, f"通道帧号不连续，预期第 {number} 帧")
        seen = set()
        for entry in frame["passes"]:
            name = entry["name"]
            require(isinstance(name, str) and name and name not in seen, f"第 {number} 帧通道重名或缺名")
            require(entry["available"] is True, f"第 {number} 帧缺少 {name} 时间戳")
            seen.add(name)
            counts[name] = counts.get(name, 0) + 1
            ms = duration(entry["milliseconds"], allow_zero=True)
            if number > WARMUP:
                if scene == "Observatory" and name == flare:
                    diffraction[number-WARMUP-1] = ms
                else:
                    samples.setdefault(name, []).append(ms)
        if scene == "Observatory":
            require((flare in seen) == (number in solar), f"第 {number} 帧的衍射通道与太阳投影不符")
            seen.discard(flare)
        if number > WARMUP:
            require(len(seen) == PASS_COUNTS[scene] and seen == samples.keys()
                    and required <= seen,
                    f"第 {number} 帧的稳态通道集合不符")
    require(len(summary) == len(counts) and counts == {s["name"]: s["samples"] for s in summary},
            "分通道样本数与播放器汇总不一致")
    active = sum(i > WARMUP for i in solar)
    if active:
        samples[flare] = diffraction
    costs = {name: {"p95Ms": p95(values), "meanMs": mean(values),
                    "tailMeanMs": mean(values[i] for i in tail)}
             for name, values in samples.items()}
    if active:
        costs[flare]["activeSamples"] = active
    return costs


def orbit_digest(runtime, meta):
    rows = runtime["routeFrames"]
    require(len(rows) == runtime["replayedActions"] == FRAMES and runtime["fixedSteps"] == FRAMES - 1
            and runtime["replayDelayedFrames"] == 0, "环绕回放帧、动作或固定步数不符")
    scale = runtime["sceneUpscaling"]
    require(scale["path"] == "native" and scale["enabled"] is False and scale["scalePercent"] == 100
            and (scale["renderWidth"], scale["renderHeight"]) == (1920, 1080), "环绕回放使用了缩放")
    require((meta["staticOpaqueHits"], meta["staticShadowHits"]) == (0, 1),
            "环绕回放的静态快照或阴影复用次数不符")
    track = []
    positions = set()
    for i, row in enumerate(rows, 1):
        camera, target, fov = row["camera"], row["target"], row["viewFovRadians"]
        require(row["frame"] == i and len(camera) == len(target) == 3
                and all(type(v) in (int, float) and math.isfinite(v) for v in (*camera, *target, fov))
                and 0 < fov < math.pi, f"第 {i} 帧相机数据不完整")
        if i > WARMUP:
            require(camera != track[-1][1] and tuple(camera) not in positions, f"第 {i} 帧机位重复")
            positions.add(tuple(camera))
        track.append((i, camera, target, fov))
    return sha256(json.dumps(track, separators=(",", ":")).encode()).hexdigest()


def evaluate(path: Path, scene: str, *, profile: bool, orbit=False):
    digests = {}

    def read(file):
        data = file.read_bytes()
        digests[file.name] = sha256(data).hexdigest()
        return data.decode("utf-8-sig")

    meta = json.loads(read(path))
    asset = meta.get("asset")
    require(isinstance(asset, str) and PureWindowsPath(asset).name == SCENE_MODELS[scene],
            f"{scene} 预期使用 {SCENE_MODELS[scene]}，计时记录中的模型为 {asset!r}")
    require((meta["width"], meta["height"], meta["sceneWidth"], meta["sceneHeight"])
            == (1920, 1080, 1920, 1080), "输出与场景必须为原生 1920×1080")
    pacing = meta["framePacing"]
    require(pacing["maximumRate"] == 0 and pacing["presentMode"] == "OFFSCREEN"
            and pacing["vsync"] is False, "需要离屏不限速样本")
    require(meta["pipelineInspection"]["failed"] == 0, "存在管线检查失败")
    raw = meta["cpuFrame"]
    require(meta["samples"] == raw["attempts"] == raw["completedFrames"]
            == len(raw["workSamplesMs"]) == FRAMES and raw["sampleOffsetFrame"] == 0,
            "CPU 与 GPU 样本数或起点不一致")
    cpu = [duration(v) for v in raw["workSamplesMs"]]
    gpu = []
    for number, row in enumerate(csv.DictReader(read(path.with_suffix(".csv")).splitlines()), 1):
        require(row["frame"] == str(number), f"GPU 帧号不连续，预期第 {number} 帧")
        gpu.append(duration(float(row["frameMs"])))
    require(len(gpu) == FRAMES, "GPU 原始帧数不完整")
    scored = gpu[WARMUP:]
    # 耗时相同按帧号选取，所有通道使用同一组最慢整帧。
    tail = sorted(sorted(range(len(scored)), key=lambda i: -scored[i])[:len(scored) // 20])
    summary = meta["gpuPassTimings"]
    require(isinstance(summary, list) and bool(summary) == profile, "整帧和分通道诊断须分开复算")
    passes = {}
    track = None
    solar = set()
    if orbit:
        require(scene == "OceanCoast", "环绕检查只适用于 OceanCoast")
        track = orbit_digest(json.loads(read(path.with_name("runtime.json"))), meta)
    if scene == "Observatory":
        runtime = json.loads(read(path.with_name("runtime.json")))
        require(runtime["scene"] == "ocean-observatory" and runtime["activeScripts"] == 2
                and not runtime["scriptErrors"] and not runtime["presentationErrors"]
                and runtime["fixedSteps"] == FRAMES - 1 and len(runtime["routeFrames"]) == FRAMES,
                "观测站场景、脚本或步数不符")
        views = []
        for i, row in enumerate(runtime["routeFrames"], 1):
            eye, target, fov = row["camera"], row["target"], row["viewFovRadians"]
            require(row["frame"] == i and row["levelReference"] == "assets:/underwater.azurelevel"
                    and not row["loadError"] and not row["loading"] and not row["scriptErrors"]
                    and not row["presentationErrors"] and len(eye) == len(target) == 3
                    and all(math.isfinite(v) for v in (*eye, *target)) and 0 < fov < math.pi
                    and math.dist(eye, target) > .01, f"观测站机位错误 {i}")
            # The scene transform precedes the first interpolated script pose by two frames.
            require(i <= 2 or eye[1] < -3, f"观测站水下机位离开测区 {i}")
            views.append([i, eye, target, fov])
        poses = {tuple(row[1]) for row in views[WARMUP:]}
        require(len(poses) in (1, FRAMES - WARMUP), "观测站机位应固定或逐帧移动")
        track = sha256(json.dumps(views, separators=(",", ":")).encode()).hexdigest()
        if profile:
            level = json.loads(read(path.parent / "project/assets/underwater.azurelevel"))
            solar = solar_frames(level, runtime["routeFrames"])
    if profile:
        lines = read(path.with_suffix(".passes.jsonl")).splitlines()
        passes = profile_costs(lines, summary, scene, tail, solar)
    cpu_ms, gpu_ms = p95(cpu[WARMUP:]), p95(scored)
    return {"device": meta["gpu"], "scene": scene, "asset": meta.get("asset"),
            "profile": profile, "sha256": digests, "track": track,
            "warmup": WARMUP, "samples": len(scored), "cpuWorkP95Ms": cpu_ms, "gpuP95Ms": gpu_ms,
            "gpuLimitMs": GPU_LIMIT_MS[scene], "withinBudget": cpu_ms <= 8 and gpu_ms <= GPU_LIMIT_MS[scene],
            "tailFrames": [WARMUP + i + 1 for i in tail], "passes": passes}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene", choices=GPU_LIMIT_MS)
    parser.add_argument("timing", type=Path, nargs="+", help="一份或多份同场景 timing.json")
    parser.add_argument("--profile", action="store_true", help="核对独立的分通道诊断")
    parser.add_argument("--orbit", metavar="SHA256", help="核对近岸连续运动及预登记的相机轨迹摘要")
    args = parser.parse_args()
    failed = False
    for path in args.timing:
        try:
            result = evaluate(path, args.scene, profile=args.profile, orbit=args.orbit is not None)
            if args.orbit is not None and result["track"] != args.orbit:
                result["error"] = "相机轨迹、目标或视场与预登记数据不一致"
                failed = True
            failed |= not result["withinBudget"]
        except (OSError, ValueError, KeyError, TypeError, OverflowError, csv.Error) as error:
            result = {"error": str(error)}
            failed = True
        print(json.dumps({"path": str(path), **result}, ensure_ascii=False))
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
