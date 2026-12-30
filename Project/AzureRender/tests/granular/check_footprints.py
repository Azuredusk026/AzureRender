"""对照相同动作的原始帧，检查行走时逐步承重、停下后足迹自行消退。"""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
from pathlib import Path
import sys

import numpy as np

from check_journey import require
from check_support import heights
from compare_imprints import contact_patches, contacts, difference, matched_pair, read, sole_center

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "projects/dune-sea/replay"))
from journey import FPS, WARMUP, footfalls


def released_steps(rows, bed):
    stamps, slides = contacts(rows)
    require(not any(slides), "足迹回放中发生滑行")
    require(all(not row["animations"][0]["footPlant"].get("surface", {}).get("pulseStrength")
                for row in rows), "沙浪干扰了自然回填")
    stop = np.array(rows[-1]["characters"][0]["position"])
    # Exclude the initial stance and the footprints still bearing weight at rest.
    marks = [(i, p) for i, p in stamps if .85 < np.linalg.norm(stop - p) < 4.]
    require(len(marks) >= 3, "可见的独立脚印不足")
    frames, points = zip(*marks)
    points = np.array(points)
    points[:, 1] = heights(bed, points)
    return frames, points


def measure(rows, bed, delta):
    frames, points = released_steps(rows, bed)

    def contrast(i, marks, radius):
        patches = list(contact_patches(rows[i], delta(i), marks, radius))
        require(len(patches) == len(marks), f"第 {i} 帧足迹超出画面")
        return [float(np.mean(np.abs(patch))) for patch in patches]

    offsets = [-1, 0, 2, 5, 8, 12]
    impacts = [[contrast(i + k, [p], .22)[0] for k in offsets] for i, p in zip(frames, points)]
    # Average the absolute residual in the same world-space disks. Use the
    # temporal median over three frames to limit the influence of passing dust.
    groups = [WARMUP + round(second * FPS) for second in (5, 8, 12, 14.5)]
    windows, support = [], []
    stop = rows[-1]["characters"][0]["position"]
    feet = rows[-1]["animations"][0]["footPlant"]["feet"]
    planted = np.array([sole_center(foot) for foot in feet])
    planted[:, 1] = heights(bed, planted)
    marks = np.vstack((points, planted))
    for start in groups:
        values = []
        for i in (start, start + FPS // 2, start + FPS):
            row = rows[i]
            require(np.linalg.norm(np.subtract(row["characters"][0]["position"], stop)) < .002,
                    "回填观测期间角色发生位移")
            for key in ("camera", "target"):
                require(np.linalg.norm(np.subtract(row[key], rows[-1][key])) < .01, "取样时镜头仍在移动")
            feet = row["animations"][0]["footPlant"]["feet"]
            require(len(feet) == 2 and all(f["down"] for f in feet), "回填观测期间双脚未站稳")
            values.append(contrast(i, marks, .15))
        medians = np.median(values, axis=0).tolist()
        windows.append(medians[:len(points)])
        support.append(medians[len(points):])
    return dict(contacts=list(frames), offsets=offsets, landing=impacts,
                recoveryStarts=groups, recovery=windows, support=support)


def validate(result):
    for frame, series in zip(result["contacts"], result["landing"]):
        before, first, early, middle, late, full = series
        require(full > 8 and first < full * .45 and first - before < 4,
                f"第 {frame} 帧出现完整脚印或承重不足")
        require(first < early < middle < late < full and full - middle > 1.,
                f"第 {frame} 帧之后没有逐步承重")
    start, middle, late, end = np.median(result["recovery"], axis=1)
    require(start > 3 and start > middle > late > end, "停步后同一排足迹未逐渐变浅")
    require(end < 1.2 and end < start * .15, "停步后仍有明显残留")
    for first, last in zip(result["recovery"][0], result["recovery"][-1]):
        require(last < .25 * first, "有单枚足迹未回填")
    for old, loaded in zip(result["recovery"], result["support"], strict=True):
        require(min(loaded) > 2 * np.median(old), "承重中的鞋印也在消退")
    require(min(result["support"][-1]) > 8, "停步末段脚下的压痕过浅")


def compare(active, control):
    data = matched_pair(active, control, ("steps", "steps-control"), "actor", "")
    require(read(active / "actions.json")["actions"] == footfalls(), "需要足迹回放的固定输入")
    bed = control / "control/assets/bed.glb"
    require(sha256(bed.read_bytes()).hexdigest() == data["files"]["bed.glb"], "碰撞网格已改变")
    rows = read(active / "runtime.json")["routeFrames"]
    require(len(rows) == WARMUP + 16 * FPS, "需要 16 秒足迹回放及预热")
    return measure(rows, bed, lambda i: difference(active, control, i))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("steps", type=Path)
    parser.add_argument("control", type=Path)
    args = parser.parse_args()
    report = compare(args.steps, args.control)
    print(json.dumps(report, indent=2))
    validate(report)
