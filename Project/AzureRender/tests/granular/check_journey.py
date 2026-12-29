"""复算原生角色轨迹、足底事件和颗粒地表的帧预算。"""
from __future__ import annotations

from collections import Counter, defaultdict
import csv
from hashlib import sha256
import json
import math
from pathlib import Path
from statistics import mean, quantiles


def require(condition, message):
    if not condition:
        raise ValueError(message)


def p95(samples):
    return quantiles(samples, n=100, method="inclusive")[94]


def route(path: Path, actions, count, *, full=False):
    report = json.loads(path.read_bytes())
    rows = report["routeFrames"]
    require(report["fixedSteps"] == count - 1 and len(rows) == count, "回放时钟或帧数不符")
    require(not report["replayDelayedFrames"] and report["replayedActions"] == len(actions),
            "输入未按时消费")
    require(not report["scriptErrors"] and not report["presentationErrors"], "脚本或表现层报错")
    stats = Counter()
    phases = Counter()
    trace = []
    distances = []
    previous = [False, False]
    last = None
    for i, row in enumerate(rows, 1):
        require(row["frame"] == i and not row["loadError"] and not row["loading"]
                and not row["scriptErrors"] and not row["presentationErrors"], f"第 {i} 帧状态异常")
        actor, = [a for a in row["characters"] if a["node"] == "manny"]
        animation, = [a for a in row["animations"] if a["node"] == "manny"]
        pos = actor["position"]
        eye = row["camera"]
        require(all(math.isfinite(v) for v in pos + eye + row["target"]), f"第 {i} 帧出现非法坐标")
        if last is not None:
            distances.append(math.dist(last, pos))
        last = pos
        stats["obstructed"] += int(row["cameraObstructed"])
        phases[actor["state"]] += 1
        feet = animation["footPlant"]
        signal = feet.get("surface")
        soles = [(s["heel"], s["sole"], s["down"]) for s in feet["feet"]] if signal is not None else []
        trace.append((i, pos, eye, row["target"], row["viewFovRadians"], actor["state"], signal, soles))
        if signal is None:
            require(i == 1, f"第 {i} 帧缺少足底采样")
            continue
        grounded = signal["grounded"]
        sliding = grounded and signal["sliding"] and signal["speed"] > .35
        require(grounded == actor["grounded"], f"第 {i} 帧支撑状态不一致")
        if not grounded:
            stats["airborne"] += 1
        if sliding:
            stats["sliding"] += 1
        if signal["charge"] >= .999:
            stats["charged"] += 1
        if signal["pulseStrength"] > 0 and signal["pulseAge"] <= 1.6:
            stats["wave"] += 1
        for side, foot in enumerate(feet["feet"]):
            require(not foot["down"] or grounded, f"第 {i} 帧空中落脚")
            down = foot["down"] and not sliding
            if down and not previous[side]:
                length = math.dist(foot["heel"], foot["sole"])
                require(.12 < length < .31, f"第 {i} 帧鞋底尺度异常")
                require(math.dist(foot["heel"], pos) < 1.5, f"第 {i} 帧足迹远离角色")
                stats["left" if side == 0 else "right"] += 1
            previous[side] = down
    travel = sum(distances)
    views = len({tuple(r["camera"]) for r in rows})
    if full:
        require(views > count * .9 and travel > 40, "角色或相机轨迹不足")
        require(max(distances) < .30, "角色单帧位移异常")
        require(all(phases[name] for name in ("gait", "stride", "glide", "brace", "jump-start", "jump-air")),
                "动作覆盖不全")
        require(min(stats["left"], stats["right"]) >= 5 and stats["sliding"] > 60,
                "双足接触或滑行不足")
        require(stats["wave"] >= 80 and stats["charged"] >= 1 and stats["airborne"] > 18,
                "蓄力、沙浪或跳跃不足")
    return dict(frames=count, actions=len(actions), poses=views, travelM=travel, maxStepM=max(distances),
                states=dict(phases), events=dict(stats),
                track=sha256(json.dumps(trace, separators=(",", ":")).encode()).hexdigest())


def slide_arcs(path: Path):
    """记录直行输入下每段滑行与首尾连线的最大水平距离。帧号与原图对应。"""
    arcs, start = [], None
    rows = json.loads(path.read_bytes())["routeFrames"]
    for i, row in enumerate(rows + [None]):
        active = row and row["animations"][0]["footPlant"].get("surface", {}).get("sliding")
        if active and start is None:
            start = i
        if active or start is None:
            continue
        if i - start >= 60:
            points = [r["characters"][0]["position"][::2] for r in rows[start:i]]
            (x, z), (u, v) = points[0], points[-1]
            length = math.hypot(u - x, v - z)
            require(length > 1, "持续滑行没有前进")
            offset = max(abs((a - x) * (v - z) - (b - z) * (u - x)) for a, b in points) / length
            arcs.append(dict(first=start, last=i - 1, chordM=length, deviationM=offset))
        start = None
    require(len(arcs) == 2, "近景需要主动滑沙和自动下坡两段持续滑行")
    return arcs


def timing(path: Path, count=600, warmup=120, *, profile=False, rate=0):
    meta = json.loads(path.read_bytes())
    require([meta[key] for key in ("width", "height", "sceneWidth", "sceneHeight")] == [1920, 1080] * 2,
            "场景和输出均需原生 1080p")
    pacing = meta["framePacing"]
    require(pacing["maximumRate"] == pacing["lastEffectiveRate"] == rate and not pacing["rateChanges"]
            and pacing["presentMode"] == "OFFSCREEN" and not pacing["vsync"], "离屏计时模式不符")
    require(meta["pipelineInspection"]["failed"] == 0, "管线检查失败")
    raw = meta["cpuFrame"]
    cpu = raw["workSamplesMs"]
    gpu = []
    with path.with_suffix(".csv").open(encoding="utf-8-sig", newline="") as f:
        for i, row in enumerate(csv.DictReader(f), 1):
            require(int(row["frame"]) == i, "GPU 帧号不连续")
            gpu.append(float(row["frameMs"]))
    require(raw["attempts"] == raw["completedFrames"] == meta["samples"] == len(cpu) == len(gpu) == count
            and raw["sampleOffsetFrame"] == 0 and 0 < warmup < count - 1, "计时区间不完整")
    require(all(math.isfinite(t) and t > 0 for t in cpu + gpu), "非法耗时")
    require(bool(meta["gpuPassTimings"]) == profile, "整帧和逐通道数据需分别采集")
    cpu, gpu = cpu[warmup:], gpu[warmup:]
    cpu95, gpu95 = p95(cpu), p95(gpu)
    result = dict(device=meta["gpu"], warmup=warmup, frames=count - warmup, maximumRate=rate,
                  pacedFrames=pacing["waitFrames"], cpuWorkMeanMs=mean(cpu), gpuMeanMs=mean(gpu),
                  cpuWorkP95Ms=cpu95, gpuP95Ms=gpu95, withinBudget=cpu95 <= 8 and gpu95 <= 16.6,
                  cpuWorkMaxMs=max(cpu), gpuMaxMs=max(gpu),
                  cpuOverBudgetFrames=sum(v > 8 for v in cpu), gpuOverBudgetFrames=sum(v > 16.6 for v in gpu))
    if profile:
        samples = defaultdict(list)
        lines = path.with_suffix(".passes.jsonl").read_text(encoding="utf-8-sig").splitlines()
        require(len(lines) == count, "通道数据不完整")
        for i, line in enumerate(lines, 1):
            record = json.loads(line)
            require(record["frame"] == i, "通道帧号不连续")
            costs = record["passes"]
            names = {entry["name"] for entry in costs}
            require(len(names) == len(costs) and "granular.surface" in names, "重复通道或地表缺失")
            for entry in costs:
                ms = entry["milliseconds"]
                require(entry["available"] and math.isfinite(ms) and ms >= 0, "无效通道时间戳")
                if i > warmup:
                    samples[entry["name"]].append(ms)
        require({"granular.evolve-0", "granular.evolve-1", "granular.spray"} <= samples.keys(),
                "缺少定步模拟或扬尘通道")
        result["passes"] = {k: dict(samples=len(v), meanMs=mean(v), p95Ms=p95(v) if len(v) > 1 else v[0])
                            for k, v in samples.items()}
    return result
