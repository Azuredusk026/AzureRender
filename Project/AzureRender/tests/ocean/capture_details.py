"""从发布工程的独立副本拍摄观测站近景。"""
import argparse
from pathlib import Path

import numpy as np
from PIL import Image

from capture_variants import SOURCE, read, replay, script, stage, write
from check_film import decode
from observatory_film import PRODUCER_RATE, digest, inputs, match_route, project_inputs, record_take, require, reserve
from observatory_views import VIEWS, sequence


def reference_source(project, previous):
    if project is None and previous is None:
        return SOURCE
    require(project is not None and previous is not None, "参照工程和验片目录需要同时指定")
    require(project_inputs(project) == read(previous / "Observatory.json")["sourceProject"], "参照工程与验片清单不符")
    return project


def prepare(run, root, view, *, source_root=None):
    project, source = stage(run, root, (view.frame,), source_root=source_root)
    path = project / "assets/underwater.azurelevel"
    level = read(path)
    view.configure(level)
    write(path, level)
    return project, source


def capture(run, folder, player, view, *, source_root=None):
    frames = (view.frame,)
    root = folder / view.name
    _, source = prepare(run, root, view, source_root=source_root)
    report = replay(root, player, source, frames, 1920, script(frames), source_root=source_root)
    view.verify(report)


def capture_motion(run, folder, player, view, *, phase="all", producer_rate=PRODUCER_RATE, source_root=None):
    """校验同机位的静帧原图和时钟，再与单次连续拍摄中的对应帧比较。"""
    shot, keys = sequence(view)
    reference = folder / view.name
    lock = read(reference / "inputs.json")
    single = read(reference / "runtime.json")
    view.verify(single)
    still = reference / "captures" / f"view-{view.frame:04d}.png"
    require(read(reference / "checksums.json") == {still.name: digest(still)}
            and read(reference / "validation.json")["passed"], "独立近景原图或回放异常")
    require(phase in ("all", "prepare", "record", "verify"), "无效的拍摄步骤")
    root = folder / (view.name + "-motion")
    project = root / "project"
    focus = dict(schemaVersion=1, actions=[dict(action="focus", focused=True, frame=0)])
    if phase in ("all", "prepare"):
        prepare(run, root, view, source_root=source_root)
        write(root / "focus.json", focus)
    initial = inputs(player, project, source_root or SOURCE)
    require(read(root / "focus.json") == focus, "近景动作脚本改变")
    require(all(initial[k] == lock[k] for k in ("player", "source", "shaders", "project"))
            and lock["frames"] == [view.frame] and lock["width"] == 1920 and not lock["coaxial"],
            "近景与连续拍摄的输入不匹配")
    movie = root / (view.name + ".mp4")
    evidence = (movie.name, "runtime.json", "inputs.json", "png-sha256.json", "frames/capture_manifest.json")
    if phase == "prepare":
        return
    if phase in ("all", "record"):
        reserve(run, 700)
        record_take(root, shot, player, movie, initial, keys, producer_rate=producer_rate)
        require(initial == inputs(player, project, source_root or SOURCE), "录制期间工程、程序或着色器改变")
        write(root / "take.json", {filename: digest(root / filename) for filename in evidence})
    if phase == "record":
        return
    reserve(run, 8)
    require(initial == read(root / "inputs.json") and read(root / "take.json") ==
            {filename: digest(root / filename) for filename in evidence},
            "近景视频、程序或记录发生变化")
    hashes = read(root / "png-sha256.json")
    require(len(hashes) == shot.warmup+shot.frames and
            all(digest(root / "frames" / f"frame_{i:06d}.png") == hashes[i] for i in keys), "近景关键帧改变")
    motion = read(root / "runtime.json")
    view.verify(motion, count=shot.warmup+shot.frames)
    rows = single["routeFrames"]
    match_route(rows, motion["routeFrames"][:len(rows)], view.name)
    native = root / "frames" / f"frame_{view.frame:06d}.png"
    with Image.open(native) as raw, Image.open(still) as photo:
        require(np.array_equal(np.asarray(photo.convert("RGB")), np.asarray(raw.convert("RGB"))),
                "连续拍摄与固定机位原图不符")
    result = decode(movie, root, shot.frames, keys, warmup=shot.warmup, waterline=())
    result.update(shot=shot.record(), sha256=digest(movie), reference=digest(still), referenceFrame=view.frame,
                  pictures=digest(root / "png-sha256.json"), runtime=digest(root / "runtime.json"))
    write(root / "verification.json", result)
    print("近景实拍", movie, result["frames"], result["sha256"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--name", default="closeups")
    parser.add_argument("--reference-project", type=Path, help="参照版本的原始工程目录")
    parser.add_argument("--previous", type=Path, help="用于核对参照工程的验片目录")
    parser.add_argument("--view", choices=[v.name for v in VIEWS], required=True)
    parser.add_argument("--motion", nargs="?", const="all", choices=("all", "prepare", "record", "verify"),
                        help="按近景原图录制六秒连续片段，可分步准备工程、录制与验片")
    parser.add_argument("--producer-rate", type=int, default=PRODUCER_RATE, help="每秒输出的原图数上限，不改变模拟步长")
    args = parser.parse_args()
    if args.name in ("", ".", "..") or Path(args.name).name != args.name:
        parser.error("需要任务内独立目录名")
    run = args.run.resolve()
    source_root = reference_source(args.reference_project, args.previous)
    view = next(v for v in VIEWS if v.name == args.view)
    if args.motion:
        capture_motion(run, run / args.name, args.player.resolve(), view, phase=args.motion,
                       producer_rate=args.producer_rate, source_root=source_root)
    else:
        capture(run, run / args.name, args.player.resolve(), view, source_root=source_root)
