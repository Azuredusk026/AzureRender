"""检查转向滑行和刹停。输入在同一个 60 Hz 物理步生效，比较各帧率共有的时刻。"""
from __future__ import annotations

import argparse
import gzip
from hashlib import sha256
import json
import math
from pathlib import Path

from check_journey import require

RATES = (30, 60, 144)
SECONDS = 7
TURNS = (("A", 69, 129, -1), ("D", 189, 259, 1))


def actions(hz):
    # 第 1 帧为时刻零。30 Hz 每帧推进两步，按键从该帧的第一步开始生效。
    keys = [dict(frame=0, action="focus", focused=True)]
    spans = [("W", 29, 359), ("C", 59, 359)]
    spans.extend((key, first, last) for key, first, last, _ in TURNS)
    for key, first, last in spans:
        for step, down in ((first, True), (last, False)):
            keys.append(dict(frame=1 + math.ceil(step * hz / 60), action="key", key=ord(key), down=down))
    return dict(schemaVersion=1, actions=sorted(keys, key=lambda item: item["frame"]))


def replay(folder, hz):
    keys = (folder / "keys.json").read_bytes()
    require(json.loads(keys) == actions(hz), f"{hz} Hz 按键或物理步不符")
    path = folder / "runtime.json"
    raw = path.read_bytes() if path.exists() else gzip.decompress((folder / "runtime.json.gz").read_bytes())
    seal = folder / "seal.json"
    if seal.is_file():
        digests = json.loads(seal.read_bytes())
        require(digests["report"] == sha256(raw).hexdigest() and digests["actions"] == sha256(keys).hexdigest(),
                f"{hz} Hz 原始记录已改变")
    data = json.loads(raw)
    rows = data["routeFrames"]
    require(len(rows) == SECONDS * hz + 1 and data["fixedSteps"] == SECONDS * 60, "帧数或物理步数不符")
    require(data["replayedActions"] == len(actions(hz)["actions"]) and not data["replayDelayedFrames"],
            "输入未按时消费")
    require(not data["scriptErrors"] and not data["presentationErrors"], "回放报错")
    points, surface = [], []
    for i, row in enumerate(rows, 1):
        errors = ("loading", "loadError", "scriptErrors", "presentationErrors")
        require(row["frame"] == i and not any(row[k] for k in errors), f"第 {i} 帧状态异常")
        actor, = row["characters"]
        graph, = row["animations"]
        require(actor["node"] == graph["node"] == "manny" and all(map(math.isfinite, actor["position"])),
                f"第 {i} 帧角色或坐标有误")
        points.append(actor["position"])
        surface.append(graph["footPlant"].get("surface", {}))
    # 取每次变向后第一个各档共有的时刻，结束点同理。
    for _, first, last, sign in TURNS:
        a, b = (first + 1) * hz // 60, (last + 1) * hz // 60
        require(sign * (points[b][0] - points[a][0]) > .6, f"{hz} Hz 转向没有响应")
        require(all(s["grounded"] and s["sliding"] for s in surface[a:b]), f"{hz} Hz 转向时脱离滑行")
    require(all(s["grounded"] and not s["sliding"] for s in surface[-hz // 2:]), "未刹停")
    require(max(math.dist(p, points[-1]) for p in points[-hz // 2:]) < .002, "刹停后漂移")
    return points


def compare(paths):
    routes = {hz: replay(path, hz) for hz, path in zip(RATES, paths)}
    result = {}
    for hz in (30, 144):
        common = math.gcd(hz, 60)
        delta = [math.dist(routes[hz][i * hz // common], routes[60][i * 60 // common])
                 for i in range(SECONDS * common + 1)]
        require(max(delta) < 1e-5, f"{hz} Hz 与 60 Hz 位置相差 {max(delta):.6f} 米")
        result[hz] = dict(allCommonFrames=len(delta), maxDistanceM=max(delta), stopDifferenceTo60M=delta[-1])
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("paths", nargs="*", type=Path, help="依次提供 30、60、144 Hz 的输入与报告目录")
    parser.add_argument("--keys", type=int, choices=RATES, help="输出指定帧率的按键 JSON")
    args = parser.parse_args()
    if not ((args.keys and not args.paths) or (not args.keys and len(args.paths) == len(RATES))):
        parser.error("请指定 --keys 或三个回放目录")
    print(json.dumps(actions(args.keys) if args.keys else compare(args.paths), indent=2))
