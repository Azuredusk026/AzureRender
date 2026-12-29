"""固定机位下检查无输入滑移、风沙覆盖、时间变化和局部遮挡。"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import numpy as np

from compare_imprints import matched_pair, picture, read, require, samples


def wind_shift(first, second):
    """分三个景深区域匹配风沙的亮度差。相机朝向固定时，关卡风向投影朝右。"""
    # Use local normalised correlation. Different depths have different
    # apparent speeds, so a single full-screen translation is a poor fit.
    offsets = []
    for top in (28, 48, 68):
        patch = first[top:top + 12, 42:150]
        a = patch - patch.mean()
        if a.std() < 1:
            continue
        best, shift = 0., 0
        for dy in range(-12, 6, 2):
            for dx in range(-42, 43, 2):
                other = second[top + dy:top + dy + 12, 42 + dx:150 + dx]
                b = other - other.mean()
                scale = float(np.linalg.norm(b))
                if scale < 1:
                    continue
                similarity = float((a * b).sum()) / scale
                if similarity > best:
                    best, shift = similarity, dx
        if best >= .6 * np.linalg.norm(a):
            offsets.append(shift * 10)
    return offsets


def measure(wind, calm):
    matched_pair(wind, calm, ("wind", "calm"), "driftDensity", 0)
    rows = read(wind / "runtime.json")["routeFrames"]
    require(read(wind / "actions.json")["actions"] == [dict(frame=0, action="focus", focused=True)],
            "固定机位不能有移动或视角输入")
    require(len(rows) == 396, "固定机位的帧数不符")
    positions = np.array([row["characters"][0]["position"] for row in rows[30:]])
    eyes = np.array([row["camera"] for row in rows[60:]])
    drift = np.linalg.norm(positions - positions[0], axis=1)
    camera = np.linalg.norm(eyes - eyes[0], axis=1)
    require(all(row["characters"][0]["grounded"] for row in rows[30:]), "停步后失去地面支撑")
    levels, changes, offsets = [], [], []
    previous = None
    # Sample discs up the torso and head of the standing mannequin. A low
    # plume may cross its shadow while the upper body stays legible.
    markers = np.array([[0., y, 0.] for y in (1., 1.25, 1.45, 1.68)])
    for i in range(36, len(rows), 30):
        light = (picture(wind, i) - picture(calm, i)) @ np.array([.2126, .7152, .0722], dtype=np.float32)
        points = markers + rows[i]["characters"][0]["position"]
        body = samples(rows[i], np.abs(light), points)
        require(len(body) == len(points), "角色上身超出固定机位的画幅")
        # A flat, moving screen tint would change the whole image. Measure both
        # temporal movement and the area left untouched by the wind.
        sample = dict(frame=i, affected=float(np.mean(np.abs(light) > 5)),
                      p99=float(np.percentile(np.abs(light), 99)), upperBodyMax=max(body))
        levels.append(sample)
        reduced = light.reshape(108, 10, 192, 10).mean(axis=(1, 3))
        if previous is not None:
            prior, last = previous
            changes.append(float(np.mean(np.abs(light - prior) > 5)))
            sample["horizontalPixels"] = wind_shift(last, reduced)
            offsets.extend(sample["horizontalPixels"])
        previous = light, reduced
    return dict(startFrame=30, endFrame=len(rows) - 1, maxDriftM=float(drift.max()),
                maxCameraDriftAfter60M=float(camera.max()), samples=levels,
                changedFractionMedian=float(np.median(changes)), matches=len(offsets),
                rightward=sum(v > 0 for v in offsets))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("wind", type=Path)
    parser.add_argument("calm", type=Path)
    args = parser.parse_args()
    result = measure(args.wind, args.calm)
    print(json.dumps(result, indent=2))
    require(result["maxDriftM"] < .002, "停步后仍在沿坡滑移")
    require(result["maxCameraDriftAfter60M"] < .002, "机位没有稳定")
    fractions = [entry["affected"] for entry in result["samples"]]
    require(float(np.median(fractions)) > .005 and max(fractions) < .55, "风沙不可见或大范围遮挡视野")
    require(max(entry["upperBodyMax"] for entry in result["samples"]) < 16, "风沙过度遮挡角色上身")
    require(result["changedFractionMedian"] > .005, "贴地风沙缺少动态变化")
    require(result["matches"] >= 11 and result["rightward"] >= .7 * result["matches"],
            "固定机位下的主要风沙运动与风向不符")
