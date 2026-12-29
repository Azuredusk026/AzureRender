"""核对固定前进方向下的两段滑行是否随当地横坡向低处偏移。"""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
from statistics import correlation
import sys

from check_journey import require, slide_arcs
from compare_imprints import checked_inputs, read

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "projects/dune-sea/replay"))
from journey import FPS, straight_slide


def response(rows, arc):
    # Fixed W at the initial yaw points along -Z. For an upward unit normal
    # n, the X component of tangential gravity is g * n.y * n.x.
    downhill, velocity, yaw = [], [], []
    for i in range(arc["first"] + FPS // 10, arc["last"]):
        actor = rows[i]["characters"][0]
        x, y, _ = actor["movement"]["groundNormal"]
        a, _, b = rows[i - 1]["characters"][0]["position"]
        u, _, v = actor["position"]
        downhill.append(x * y)
        velocity.append((u - a) * FPS)
        yaw.append(math.degrees(math.atan2(u - a, b - v)))
    clear = [x * v > 0 for x, v in zip(downhill, velocity) if abs(x) > .04]
    coefficient = 0.
    if min(velocity) != max(velocity) and min(downhill) != max(downhill):
        coefficient = correlation(downhill, velocity)
    return dict(**arc, samples=len(clear), downhill=sum(clear), correlation=coefficient,
                largestTurnDeg=max(abs(a - b) for a, b in zip(yaw, yaw[1:])),
                maxHeadingDeg=max(map(abs, yaw)))


def measure(root):
    checked_inputs(root, "slide")
    require(read(root / "actions.json")["actions"] == straight_slide(), "需要固定前进方向的滑行输入")
    path = root / "runtime.json"
    rows = read(path)["routeFrames"]
    arcs = slide_arcs(path)
    require(arcs == read(root / "summary.json")["arcs"], "滑行摘要与记录不符")
    return [response(rows, arc) for arc in arcs]


def validate(arcs):
    for arc in arcs:
        require(arc["deviationM"] > .1, "横坡滑行过于平直")
        require(arc["samples"] >= 30 and arc["downhill"] >= .9 * arc["samples"]
                and arc["correlation"] > .8, "侧向速度没有跟随横坡")
        require(arc["largestTurnDeg"] < 8 and arc["maxHeadingDeg"] < 24, "直行时突然转向或偏转过大")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("slide", type=Path)
    args = parser.parse_args()
    result = measure(args.slide)
    print(json.dumps(result, indent=2))
    validate(result)
