"""用同轨迹的实录和对照采集生成离线回看页。"""
from __future__ import annotations

import argparse
from hashlib import file_digest
import json
import math
from pathlib import Path
import shutil

from journey import COUNT, FPS, WARMUP

# 帧号包含预热，播放器时间轴从第一帧有效画面开始。
SHOTS = [
    (156, "交替脚印", "左右脚交替留下凹痕。脚下的风纹被压平，鞋印边缘堆起一圈细砂。"),
    (306, "背坡滑痕", "越过沙脊后，角色顺坡滑行。左右脚各自压出一道浅沟，转弯时外侧堆起碎沙。"),
    (516, "谷底蓄力", "在谷底按住空格。机器人压低重心，脚下逐渐亮起，身后的脚印仍然保留。"),
    (576, "沙浪扩散", "松开空格，环形波峰从脚下向外推开。注意画面右侧，沙浪正在抹去之前留下的脚印和滑沟。"),
    (786, "跳跃落地", "按 E 起跳，越过缓坡后落地。落点留下一圈压痕，细沙向外散开。"),
    (1475, "坡面停步", "松开方向键，双脚沿坡面站稳。镜头转向侧后方，回看最后一次滑行留下的弧形沟槽。"),
]


def read(path):
    return json.loads(path.read_bytes())


def verify(path, expected):
    with path.open("rb") as stream:
        if file_digest(stream, "sha256").hexdigest() != expected:
            raise ValueError(f"采集文件与记录不一致 {path}")


def route(rows):
    """按实际三维路程累计里程，在俯视图上每 0.1 秒标记位置。"""
    points = [row["characters"][0]["position"] for row in rows[WARMUP:]]
    if len(points) != COUNT:
        raise ValueError("角色轨迹不完整")
    x0, _, z0 = points[0]
    total, samples = 0., []
    for i, (x, y, z) in enumerate(points):
        if i:
            total += math.dist(points[i - 1], (x, y, z))
        if i % (FPS // 10) == 0 or i == COUNT - 1:
            u, v = 16 + (z0 - z) * 5.5, 56 + (x - x0) * 5.5
            if not (10 < u < 280 and 8 < v < 106 and math.isfinite(total)):
                raise ValueError("路线超出地图范围")
            samples.append([round(u, 2), round(v, 2), round(total, 2)])
    return samples


def detail_clips(inputs, output):
    copies = [(Path(__file__).with_name("detail.html"), output / "detail.html")]
    names = ["Slide-Old", "Slide", "Wind", "Calm"]
    modes = ["slide", "slide", "wind", "calm"]
    records = []
    for root, name, mode in zip(inputs, names, modes, strict=True):
        capture = read(root / "summary.json")
        clip = capture["movie"]
        if capture["mode"] != mode or clip["frames"] != FPS * 6 or clip["fps"] != FPS:
            raise ValueError(f"需要六秒实录 {name}")
        verify(root / "inputs.json", capture["inputDigest"])
        inputs_record = read(root / "inputs.json")
        verify(root / "actions.json", inputs_record["actions"])
        verify(root / "DuneSea.mp4", clip["sha256"])
        copies.append((root / "DuneSea.mp4", output / f"{name}.mp4"))
        records.append((inputs_record["actions"], capture["route"]))
    if records[0][0] != records[1][0] or records[2] != records[3]:
        raise ValueError("两版滑行输入或风沙对照机位不一致")
    return copies


def export(film, control, output, detail=None):
    a, b = [read(p / "summary.json") for p in (film, control)]
    if a["mode"] != "film" or b["mode"] != "control" or a["route"] != b["route"]:
        raise ValueError("需要同一条路线的主片和对照")
    movie = film / "DuneSea.mp4"
    verify(movie, a["movie"]["sha256"])
    copies = [(movie, output / movie.name)]
    for root, summary, label in ((film, a, "on"), (control, b, "off")):
        hashes = root / "png-sha256.json"
        verify(hashes, summary["originals"])
        frames = read(hashes)
        for i, *_ in SHOTS:
            path = root / "frames" / f"frame_{i:06d}.png"
            verify(path, frames[i])
            copies.append((path, output / "frames" / f"{i}-{label}.png"))

    track = route(read(film / "runtime.json")["routeFrames"])
    html = Path(__file__).with_suffix(".html").read_text(encoding="utf-8")
    shots = ",\n".join("  " + json.dumps(s, ensure_ascii=False) for s in SHOTS)
    html = html.replace("__SHOTS__", "[\n" + shots + "\n]")
    html = html.replace("__ROUTE__", json.dumps(track, separators=(",", ":")))
    if detail:
        copies.extend(detail_clips(detail, output))
        html = html.replace("<!-- detail -->", '<a class="detail" href="detail.html">滑痕与风沙</a>')
    output.mkdir()
    (output / "frames").mkdir()
    for source, target in copies:
        shutil.copyfile(source, target)
    (output / "index.html").write_text(html, encoding="utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("film", type=Path)
    parser.add_argument("control", type=Path)
    parser.add_argument("output", type=Path, help="受管运行内的新目录")
    parser.add_argument("--detail", nargs=4, type=Path, metavar=("旧版滑行", "新版滑行", "有风", "无风"))
    args = parser.parse_args()
    export(args.film, args.control, args.output, args.detail)
