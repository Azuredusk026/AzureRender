"""从播放器原始记录复算海天短测的 1080p 帧预算和长帧通道成本。"""

import argparse
import csv
from hashlib import sha256
import json
import math
from pathlib import Path
from statistics import mean, quantiles
import sys


FRAMES = 600
WARMUP = 120
GPU_LIMIT_MS = {"OceanClouds": 8, "OceanCloudsMesh": 8, "OceanCoast": 10}
PASS_COUNTS = {"OceanClouds": 22, "OceanCloudsMesh": 26, "OceanCoast": 25}


def require(condition, message):
    if not condition:
        raise ValueError(message)


def duration(value, *, allow_zero=False):
    require(type(value) in (int, float) and math.isfinite(value)
            and (value >= 0 if allow_zero else value > 0), f"无效耗时 {value!r}")
    return value


def p95(samples):
    return quantiles(samples, n=100, method="inclusive")[94]


def profile_costs(lines, summary, scene, tail):
    require(len(lines) == FRAMES, "分通道记录帧数不完整")
    samples = {}
    counts = {}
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
                samples.setdefault(name, []).append(ms)
        if number > WARMUP:
            require(len(seen) == PASS_COUNTS[scene] and seen == samples.keys()
                    and {"ocean.projected-grid", "clouds.ray-march"} <= seen,
                    f"第 {number} 帧的稳态通道集合不符")
    require(len(summary) == len(counts) and counts == {s["name"]: s["samples"] for s in summary},
            "分通道样本数与播放器汇总不一致")
    return {name: {"p95Ms": p95(values), "meanMs": mean(values),
                   "tailMeanMs": mean(values[i] for i in tail)}
            for name, values in samples.items()}


def evaluate(path: Path, scene: str, *, profile: bool):
    digests = {}

    def read(file):
        data = file.read_bytes()
        digests[file.name] = sha256(data).hexdigest()
        return data.decode("utf-8-sig")

    meta = json.loads(read(path))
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
    if profile:
        lines = read(path.with_suffix(".passes.jsonl")).splitlines()
        passes = profile_costs(lines, summary, scene, tail)
    cpu_ms, gpu_ms = p95(cpu[WARMUP:]), p95(scored)
    return {"device": meta["gpu"], "scene": scene, "asset": meta.get("asset"),
            "profile": profile, "sha256": digests,
            "warmup": WARMUP, "samples": len(scored), "cpuWorkP95Ms": cpu_ms, "gpuP95Ms": gpu_ms,
            "gpuLimitMs": GPU_LIMIT_MS[scene], "withinBudget": cpu_ms <= 8 and gpu_ms <= GPU_LIMIT_MS[scene],
            "tailFrames": [WARMUP + i + 1 for i in tail], "passes": passes}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("scene", choices=GPU_LIMIT_MS)
    parser.add_argument("timing", type=Path, nargs="+", help="一份或多份同场景 timing.json")
    parser.add_argument("--profile", action="store_true", help="核对独立的分通道诊断")
    args = parser.parse_args()
    failed = False
    for path in args.timing:
        try:
            result = evaluate(path, args.scene, profile=args.profile)
            failed |= not result["withinBudget"]
        except (OSError, ValueError, KeyError, TypeError, OverflowError, csv.Error) as error:
            result = {"error": str(error)}
            failed = True
        print(json.dumps({"path": str(path), **result}, ensure_ascii=False))
    return int(failed)


if __name__ == "__main__":
    sys.exit(main())
