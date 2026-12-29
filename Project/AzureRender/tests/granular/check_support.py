"""根据沙丘实际的碰撞三角形，复核录制时的双足支撑与相机距离。"""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import sys

import numpy as np

from check_journey import require

PROJECT = Path(__file__).resolve().parents[2] / "projects/dune-sea"
sys.path.insert(0, str(PROJECT / "authoring"))
from binary_gltf import load, samples


def heights(bed, points):
    doc, data = load(bed)
    primitive, = doc["meshes"][0]["primitives"]
    grid = samples(doc, data, primitive["attributes"]["POSITION"])
    n = math.isqrt(len(grid))
    grid = grid.reshape(n, n, 3)
    origin = grid[0, 0, ::2]
    step = grid[0, 1, 0] - origin[0]
    require(step > 0 and np.allclose(grid[1, 0, 2] - origin[1], step), "碰撞网格间距异常")
    uv = (points[..., ::2] - origin) / step
    require(np.all((uv >= 0) & (uv < n - 1)), "采样点越出碰撞网格")
    i, j = np.moveaxis(np.floor(uv).astype(int), -1, 0)
    u, v = uv[..., 0] - i, uv[..., 1] - j
    # The course splits each quad along (i+1,j) -- (i,j+1).
    a, b = grid[j, i, 1], grid[j, i + 1, 1]
    c, d = grid[j + 1, i, 1], grid[j + 1, i + 1, 1]
    return np.where(u + v <= 1, a + u * (b - a) + v * (c - a),
                    d + (1 - u) * (c - d) + (1 - v) * (b - d))


def measure(path, bed):
    points = []
    booms = []
    supported = []
    unloaded = []
    entry_travel = []
    resting = []
    contacts = []
    last = None
    age = still = 0
    for row in json.loads(path.read_bytes())["routeFrames"]:
        anim, = [a for a in row["animations"] if a["node"] == "manny"]
        feet = anim["footPlant"]
        state = feet.get("surface", {})
        previous, last = last, feet["feet"]
        if state.get("grounded"):
            contacts.extend([foot["heel"], foot["sole"]] for foot in last if foot["down"])
        stopping = state.get("grounded") and not state["sliding"] and state["speed"] < .15
        still = still + 1 if stopping else 0
        if still > 12:
            resting.append([[foot["heel"], foot["sole"]] for foot in last])
        if not state.get("sliding") or not state["grounded"] or state["speed"] <= .35:
            age = 0
            continue
        age += 1
        booms.append(math.dist(row["camera"], row["target"]))
        # The walk-to-glide graph blends for .18 s. Count support on the
        # sustained pose, while checking the boom across the entire slide.
        if age <= 11:
            if previous:
                entry_travel.extend(math.dist(a["sole"], b["sole"]) for a, b in zip(previous, last))
            continue
        points.append([[foot[k] for k in ("heel", "sole")] for foot in feet["feet"]])
        supported.append(all(foot["down"] for foot in feet["feet"]))
        unloaded.extend(not foot["down"] and min(foot["confidence"], foot["weight"]) >= .99
                        for foot in feet["feet"])
    require(len(points) >= 60, "稳定滑行帧不足")
    require(len(resting) >= 12 and contacts, "缺少停止后的双足姿态或有效落脚")
    # Sample the actual collision triangles for all phases in one pass.
    markers = np.concatenate([np.reshape(points, (-1, 2, 3)), np.reshape(resting, (-1, 2, 3)), contacts])
    require(np.isfinite(markers).all(), "脚部坐标异常")
    signed, idle, loaded = np.split(markers[..., 1] - heights(bed, markers),
                                    [2 * len(points), 2 * (len(points) + len(resting))])
    gaps = np.abs(signed)
    # A single missing event restarts the runner's pressure history. Check
    # only fully weighted soles with both ends within 2 mm of the mesh.
    missed = int(np.count_nonzero(np.asarray(unloaded) & (gaps.max(axis=1) < .002)))
    return dict(steadyFrames=len(points), plantedFrames=sum(supported), minBoomM=min(booms),
                missedLoadedSoles=missed,
                maxEntryFootStepM=max(entry_travel),
                restingFrames=len(resting), restingP95M=float(np.percentile(np.abs(idle), 95)),
                restingWorstM=float(np.abs(idle).max()),
                maxContactGapM=float(np.abs(loaded).min(axis=1).max()),
                lowestM=float(signed.min()), highestM=float(signed.max()),
                absP95M=float(np.percentile(gaps, 95)), absP99M=float(np.percentile(gaps, 99)))


def validate(result):
    require(result["minBoomM"] >= 5, "下坡镜头过近")
    require(result["maxEntryFootStepM"] < .32, "切入滑行时单帧前掌移动过大")
    require(result["plantedFrames"] >= .98 * result["steadyFrames"], "持续滑行时双足离地")
    require(result["missedLoadedSoles"] == 0, "整只鞋底贴地且负荷稳定时丢失接触")
    require(result["absP95M"] < .04 and result["absP99M"] < .06, "滑行时鞋底与坡面距离过大")
    require(result["maxContactGapM"] < .05, "标为踩地时脚跟和前掌均远离支撑面")
    require(result["restingP95M"] < .03 and result["restingWorstM"] < .055, "停步后仍有悬空或穿地")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("report", type=Path)
    parser.add_argument("--bed", type=Path, default=PROJECT / "assets/bed.glb")
    args = parser.parse_args()
    stats = measure(args.report, args.bed)
    print(json.dumps(stats, indent=2))
    validate(stats)
