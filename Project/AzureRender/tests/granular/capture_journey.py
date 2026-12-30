"""在受管目录运行同一条沙丘路线。采片、同步、整帧和通道计时分别执行。"""
from __future__ import annotations

import argparse
from contextlib import nullcontext
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

from check_journey import require, route, slide_arcs, timing
import check_support

ENGINE = Path(__file__).resolve().parents[2]
PROJECT = ENGINE / "projects/dune-sea"
sys.path[:0] = [str(ENGINE / "tools"), str(PROJECT / "replay")]
from gpu_environment import RunEnvironmentMonitor, environment_errors, wait_and_record
from ocean_showcase import Shot, check_capture, digest, encode_options, ffmpeg, reserve, verify_movie
from stream_capture import PRODUCER_RATE, pipe_command, record, write
from journey import COUNT, FPS, WARMUP, actions, footfalls, straight_slide


def trace_inputs(player, project, resources):
    tracked = [player, project, *sorted((project.parent / "assets").glob("*"))]
    tracked.extend(sorted((resources / "shaders").glob("granular*.spv")))
    return {p.name: digest(p) for p in tracked if p.is_file()}


def control_project(source, destination, mode):
    """每组对照只改动一项地表参数。"""
    shutil.copytree(source.parent / "assets", destination / "assets")
    copy = destination / source.name
    shutil.copyfile(source, copy)
    level = destination / "assets/dunes.azurelevel"
    data = json.loads(level.read_bytes())
    bed, = [n["components"]["azure.granular-surface"]["data"] for n in data["nodes"]
            if "azure.granular-surface" in n.get("components", {})]
    require(bed["actor"] == "manny", "对照关卡缺少角色引用")
    if mode == "calm":
        require(bed["driftDensity"] > 0, "主场景没有风沙")
        bed["driftDensity"] = 0
    else:
        bed["actor"] = ""
    write(level, data)
    return copy


def measure(root, cmd, kind, rate):
    timed = kind in ("profile", "budget")
    env = {k: v for k, v in os.environ.items() if not k.startswith(("VK_", "AZURERENDER_"))}
    env["PATH"] = str(Path(cmd[0]).parent) + os.pathsep + env["PATH"]
    if kind == "sync":
        env.update(VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LAYER_VALIDATE_SYNC="1",
                   VK_LAYER_SYNCVAL_SUBMIT_TIME_VALIDATION="1", VK_LAYER_REPORT_FLAGS="error,warn,info",
                   VK_LOADER_DEBUG="error,layer")
    monitor = nullcontext()
    if timed:
        device = root / "environment.json"
        evidence = wait_and_record(device, timeout=48)
        monitor = RunEnvironmentMonitor(evidence, path=device, interval=1)
    kwargs = {}
    if os.name == "nt":
        info = subprocess.STARTUPINFO()
        info.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        info.wShowWindow = 0
        kwargs["startupinfo"] = info
    with monitor, (root / "player.log").open("wb") as log:
        subprocess.run(cmd, cwd=root, env=env, stdout=log, stderr=subprocess.STDOUT, timeout=112,
                       check=True, **kwargs)
    if not timed:
        return {}
    result = timing(root / "timing.json", profile=kind == "profile", rate=rate)
    result["environmentErrors"] = environment_errors(evidence)
    return result


def film(root, cmd, shot, *, steps=False):
    movie = root / "DuneSea.mp4"
    # PNG 管道的未指定色彩会覆盖输出选项。将 BT.709 同时写入 H.264 码流。
    options = encode_options(shot, bt709=True)
    options.extend(["-x264-params", "colorprim=bt709:transfer=bt709:colormatrix=bt709"])
    pipe = pipe_command(ffmpeg(), movie, FPS, options)
    write(root / "encoder.json", pipe)
    keys = tuple(range(shot.warmup, shot.frames + shot.warmup, FPS // 2))
    if steps:
        # Original frames around three footfalls, including the instant
        # before contact. Recovery uses the regular half-second samples.
        keys += (*range(76, 96), *range(106, 128), *range(140, 158))
    kept = record(root, shot, cmd, pipe, keys)
    manifest = json.loads((root / "frames/capture_manifest.json").read_bytes())
    check_capture(shot, manifest)
    result = verify_movie(movie, [shot])
    return dict(movie=result, retained=kept, originals=digest(root / "png-sha256.json"))


def capture(args):
    kind = args.mode
    stationary = kind in ("wind", "calm")
    steps = kind in ("steps", "steps-control")
    detail = stationary or steps or kind == "slide"
    recording = detail or kind in ("film", "control")
    timed = kind in ("budget", "profile")
    frames = 16 * FPS if steps else 6 * FPS if detail else COUNT
    shot = Shot("dune-sea", "dune-sea", 0, frames, WARMUP, fps=FPS)
    count = shot.frames + shot.warmup if recording or kind == "window" else 600
    require(args.name and args.name not in (".", "..") and args.name == Path(args.name).name, "无效目录名")
    run = args.run.resolve()
    reserve(run, 1250 if recording else 128)
    root = run / args.name
    player, project = args.player.resolve(strict=True), args.project.resolve(strict=True)
    resources = args.resources.resolve(strict=True) if args.resources else player.parent
    root.mkdir()
    if kind in ("control", "steps-control", "calm"):
        project = control_project(project, root / "control", kind)
    if stationary:
        replay = [dict(frame=0, action="focus", focused=True)]
    elif kind == "slide":
        replay = straight_slide()
    elif steps:
        replay = footfalls()
    else:
        replay = [a for a in actions()["actions"] if a["frame"] < count]
    write(root / "actions.json", dict(schemaVersion=1, actions=replay))
    cmd = [player, "--project", project, "--resource-root", resources, "--save-root", root / "save",
           "--runtime-report", root / "runtime.json", "--width", 1920, "--height", 1080,
           "--fixed-frame-step", "--capture-fps", FPS, "--game-actions", root / "actions.json"]
    if kind != "window":
        cmd += ["--headless", "--qa-camera", "scene", "--qa-light", "scene"]
    if recording:
        cmd += ["--capture-dir", root / "frames", "--capture-frames", count,
                "--set", f"runtime.maxFrameRate={args.producer_rate}"]
    else:
        cmd += ["--smoke-frames", count, "--set", f"runtime.maxFrameRate={args.rate}"]
    if timed:
        cmd += ["--gpu-pass-timing" if kind == "profile" else "--gpu-timing",
                "--gpu-timing-output", root / "timing.json"]
    cmd = list(map(str, cmd))
    inputs = trace_inputs(player, project, resources)
    if recording:
        shutil.copyfile(project.parent / "assets/dunes.azurelevel", root / "recorded-level.json")
    write(root / "inputs.json", dict(files=inputs, command=cmd, actions=digest(root / "actions.json")))
    result = film(root, cmd, shot, steps=steps) if recording else measure(root, cmd, kind, args.rate)
    require(inputs == trace_inputs(player, project, resources), "采集期间输入发生变化")
    log = (root / "player.log").read_text(encoding="utf-8", errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and not any(token in log for token in
            ("VUID-", "SYNC-HAZARD", "Validation Error", "Validation Warning", "VK_ERROR_DEVICE_LOST")),
            "资源释放或 Vulkan 校验失败")
    if kind == "sync":
        require("Current Enables: VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in log,
                "同步校验层未启用")
    result.update(mode=kind, inputDigest=digest(root / "inputs.json"),
                  route=route(root / "runtime.json", replay, count, full=kind in ("film", "control", "window")))
    if kind == "profile" and project.name != "snow.azureproject":
        require(result["passes"].get("granular.drift", {}).get("samples") == result["frames"],
                "沙丘的贴地风沙通道缺帧")
    if kind == "slide":
        result["arcs"] = slide_arcs(root / "runtime.json")
    if not detail and project.name != "snow.azureproject":
        result["support"] = check_support.measure(root / "runtime.json", project.parent / "assets/bed.glb")
    write(root / "summary.json", result)
    print(json.dumps({k: v for k, v in result.items() if k not in ("retained", "passes")}, ensure_ascii=False))
    if timed:
        require(not result["environmentErrors"], "设备环境不满足计时要求")
    if kind == "budget":
        require(result["withinBudget"], "帧耗超出预算")
    if "support" in result:
        check_support.validate(result["support"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--project", type=Path, default=PROJECT / "project.azureproject")
    parser.add_argument("--resources", type=Path)
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--rate", choices=(0, 60), type=int, default=60, help="实时计时按 60 帧或不限速执行")
    parser.add_argument("--producer-rate", type=int, default=PRODUCER_RATE, choices=range(1, PRODUCER_RATE + 1),
                        help="限制录制时每秒输出的原图数。模拟和视频仍为每秒 60 帧")
    parser.add_argument("--mode", choices=("film", "control", "slide", "wind", "calm", "window", "sync",
                                           "profile", "budget", "steps", "steps-control"), required=True)
    capture(parser.parse_args())
