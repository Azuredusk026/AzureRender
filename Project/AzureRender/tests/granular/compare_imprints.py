"""将真实接触点投影到同轨迹的两组原始 PNG，检验足迹、滑沟与沙浪。"""
from __future__ import annotations

import argparse
from hashlib import sha256
import json
from pathlib import Path

import numpy as np
from PIL import Image

from check_journey import require, route
from check_support import heights


def read(path):
    return json.loads(path.read_bytes())


def checked_inputs(root, mode):
    summary = read(root / "summary.json")
    require(summary["mode"] == mode, f"需要 {mode} 的采集目录")
    inputs = root / "inputs.json"
    require(sha256(inputs.read_bytes()).hexdigest() == summary["inputDigest"], "输入清单已改变")
    record = read(inputs)
    for name, digest in (("actions.json", record["actions"]), ("png-sha256.json", summary["originals"])):
        require(sha256((root / name).read_bytes()).hexdigest() == digest, f"{name} 已改变")
    replay = read(root / "actions.json")["actions"]
    actual = route(root / "runtime.json", replay, summary["route"]["frames"], full=True)
    require(actual == summary["route"], "实际回放与采集摘要不符")
    return record, actual


def picture(root, frame):
    path = root / "frames" / f"frame_{frame:06d}.png"
    require(sha256(path.read_bytes()).hexdigest() == read(root / "png-sha256.json")[frame],
            f"第 {frame} 帧原图已改变")
    with Image.open(path) as image:
        require(image.size == (1920, 1080), "需要 1080p 原始画面")
        return np.asarray(image, dtype=np.float32)[..., :3]


def samples(row, image, positions):
    """Return median luminance difference inside a small disc centred on each contact."""
    eye = np.array(row["camera"])
    front = row["target"] - eye
    front /= np.linalg.norm(front)
    right = np.cross(front, [0., 1., 0.])
    right /= np.linalg.norm(right)
    up = np.cross(right, front)
    h, w = image.shape
    out = []
    for point in positions:
        ray = point - eye
        depth = ray @ front
        if depth <= 0:
            continue
        scale = .5 * h / np.tan(.5 * row["viewFovRadians"]) / depth
        x, y = np.rint([w * .5 + (ray @ right) * scale, h * .5 - (ray @ up) * scale]).astype(int)
        r = max(2, round(.045 * scale))
        if r <= x < w - r and r <= y < h - r:
            j, i = np.ogrid[-r:r + 1, -r:r + 1]
            patch = image[y-r:y+r+1, x-r:x+r+1]
            out.append(float(np.median(patch[i*i + j*j <= r*r])))
    return out


def contacts(rows):
    previous = [False, False]
    stamps, slide = [], []
    for i, row in enumerate(rows):
        feet = row["animations"][0]["footPlant"]
        state = feet.get("surface")
        if not state:
            continue
        gliding = state["sliding"] and state["grounded"] and state["speed"] > .35
        if gliding and i % 4 == 0:
            slide.append((i, np.array(row["characters"][0]["position"])))
        for side, foot in enumerate(feet["feet"]):
            down = foot["down"] and not gliding
            if down and not previous[side]:
                center = .46 * np.array(foot["heel"]) + .54 * np.array(foot["sole"])
                stamps.append((i, center))
            previous[side] = down
    return stamps, slide


def compare(active, control):
    a, main_path = checked_inputs(active, "film")
    b, other_path = checked_inputs(control, "control")
    require(main_path == other_path, "角色、接触或镜头有变化")
    require(a["actions"] == b["actions"], "输入不同")
    files = a["files"].keys() | b["files"].keys()
    require({k for k in files if a["files"].get(k) != b["files"].get(k)} == {"dunes.azurelevel"},
            "两组输入资源不同")
    levels = []
    for root, record in ((active, a), (control, b)):
        data = (root / "recorded-level.json").read_bytes()
        require(sha256(data).hexdigest() == record["files"]["dunes.azurelevel"], "关卡快照已改变")
        levels.append(json.loads(data))
    level, reference = levels
    node, = [n for n in level["nodes"] if n["id"] == "surface"]
    settings = node["components"]["azure.granular-surface"]["data"]
    require(settings["actor"] == "manny", "主片缺少交互角色")
    settings["actor"] = ""
    require(level == reference, "对照关卡中只有交互角色字段可以改变")
    rows = read(active / "runtime.json")["routeFrames"]
    stamps, slide = contacts(rows)

    def difference(i):
        rgb = picture(active, i) - picture(control, i)
        return rgb @ np.array([.2126, .7152, .0722], dtype=np.float32)

    def trail(frames, marks):
        result = []
        for i in frames:
            row = rows[i]
            p = np.array(row["characters"][0]["position"])
            visible = [v for k, v in marks if k < i and .85 < np.linalg.norm(p - v) < 4.]
            result.extend(samples(row, difference(i), visible))
        require(result, "没有可见的接触点")
        return dict(samples=len(result), medianDarkening=-float(np.median(result)),
                    darker=sum(v < -5 for v in result))

    result = dict(boots=trail(range(96, 247, 30), stamps), groove=trail([306, 336], slide))
    # Measure the lit front and the newly cleared annulus in the same image.
    row = rows[576]
    state = row["animations"][0]["footPlant"]["surface"]
    radius = state["pulseAge"] * (2.6 + 2.3 * state["pulseStrength"])
    theta = np.arange(128) * (2 * np.pi / 128)
    xz = np.array(state["pulseCenter"]) + np.vstack([r * np.stack((np.sin(theta), np.cos(theta)), axis=1)
                                                     for r in (radius, radius - 1.)])
    points = np.insert(xz, 1, 0., axis=1)
    bed = control / "control/assets/bed.glb"
    require(sha256(bed.read_bytes()).hexdigest() == b["files"]["bed.glb"], "碰撞网格已改变")
    points[:, 1] = heights(bed, points)
    delta = difference(576)
    front, wake = [np.abs(samples(row, delta, ring)) for ring in np.split(points, 2)]
    require(len(front) >= 64 and len(wake) >= 64, "可见沙浪样本不足")
    result.update(frontMedian=float(np.median(front)), wakeMedian=float(np.median(wake)))
    # Check exactly the same world marks before and after the wave. A
    # mostly untouched ring alone would not demonstrate erasure.
    marks = [p for i, p in stamps + slide if i < 540 and
             1.1 < np.linalg.norm(p[::2] - state["pulseCenter"]) < 4.]
    before, after = [np.abs(samples(rows[i], difference(i), marks)) for i in (546, 606)]
    require(len(before) == len(after) == len(marks) >= 3, "被沙浪扫过的可见轨迹不足")
    result.update(marks=len(marks), beforeMedian=float(np.median(before)), afterMedian=float(np.median(after)))
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("film", type=Path)
    parser.add_argument("control", type=Path)
    args = parser.parse_args()
    data = compare(args.film, args.control)
    print(json.dumps(data, indent=2))
    for key in ("boots", "groove"):
        entry = data[key]
        require(entry["samples"] >= 6 and entry["darker"] >= .75 * entry["samples"], f"{key} 压痕不明显")
    require(data["frontMedian"] > 8 and data["wakeMedian"] < 3, "沙浪前缘或回填不明显")
    require(data["beforeMedian"] > 5 and data["afterMedian"] < 3, "同一批轨迹未被沙浪清除")
