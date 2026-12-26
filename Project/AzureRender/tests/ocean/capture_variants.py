"""沿原生脚本从零播放，以同一模拟帧对照投影、采样质量与水下细节。"""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys

import numpy as np
from PIL import Image

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from ocean_showcase import digest, project_inputs, reserve
from check_water import ensure
from observatory_film import match_route

SOURCE = ROOT / "projects/OceanCloudsMesh"
LAMP = ("unlit", "surface", "clear", "shadow", "reference")
DETAIL = ("caustics", "snow", "silt", "lens")
GUIDES = dict(paths=1, boundary=2, transmission=3, interface=4, shafts=5, flux=6, particles=7)
HABITAT = ("contact", "meadow", "school")
OPTIONS = LAMP + DETAIL + HABITAT + tuple(GUIDES) + ("no-links",)
LEVEL = "assets:/underwater.azurelevel"
DEFAULT_FRAMES = (150, 936, 1014, 1086, 1164)


def read(path):
    return json.loads(path.read_bytes())


def write(path, value):
    path.write_text(json.dumps(value, ensure_ascii=False, indent=2)+"\n", encoding="utf8")


def change(level, variant):
    lamp = next(v for v in level["lights"] if v["id"] == "sweep")
    nodes = {n["id"]: n["components"] for n in level["nodes"]}
    medium = nodes["ocean"]["azure.water-medium"]["data"]
    ensure(medium.get("enabled", True) and medium.get("boundedByOcean", True) and not medium.get("diagnostic", 0),
           "请输入启用水体的正常场景")
    if variant == "unlit":
        lamp["intensity"] = 0.
    elif variant == "surface":
        medium["spotScatter"] = 0.
    elif variant == "clear":
        medium["volumeShadows"] = False
    elif variant == "reference":
        medium.update(fullResolution=True, lightSteps=64)
    elif variant == "caustics":
        medium["causticStrength"] = 0.
    elif variant == "snow":
        medium["snowDensity"] = 0.
    elif variant == "silt":
        medium["volumeDensity"] = 0.
    elif variant == "lens":
        medium.update(wideGlow=0., vignette=0., defocusPixels=0.)
    elif variant == "contact":
        nodes["ocean"]["azure.ocean-surface"]["data"]["contactFoamStrength"] = 0.
    elif variant == "no-links":
        # Retain the transforms and the tether so the school sees the same links.
        links = [n for n in level["nodes"] if n.get("resourceId") == "link-mesh"]
        ensure(links, "关卡中缺少可见链环")
        for node in links:
            node.pop("resourceId")
    elif variant in ("meadow", "school"):
        # Keep the imported models identical. Remove just the instances and
        # their driving behaviour in the copy being photographed.
        model = "meadow" if variant == "meadow" else "yellowtail"
        if variant == "school":
            nodes["station"].pop("azure.script")
        level["nodes"] = [n for n in level["nodes"] if n.get("resourceId") != model]
    elif variant in GUIDES:
        medium["diagnostic"] = GUIDES[variant]
    else:
        ensure(variant == "shadow", "未知的对照项")


def coaxial_view(level):
    """使用探照灯的物理出光点和防护罩中心轴。相机沿轴前移，避开点光源奇点。"""
    nodes = {n["id"]: n["components"] for n in level["nodes"]}
    lamp = nodes["searchlight"]["azure.transform"]["data"]
    eye = nodes["camera"]
    eye.pop("azure.script")
    direction = np.array([1., -.32, .42])
    direction /= np.linalg.norm(direction)
    pitch, yaw = math.atan2(-direction[1], -direction[2]), math.asin(-direction[0])
    roll = math.atan2(-math.sin(pitch)*math.sin(yaw), math.cos(pitch))
    lamp["rotation"] = [math.degrees(pitch), math.degrees(yaw), 0.]
    camera = np.array(lamp["translation"]) + .65*direction
    eye["azure.transform"]["data"].update(translation=camera.tolist(),
                                         rotation=[math.degrees(v) for v in (pitch, yaw, roll)])
    eye["azure.camera"]["data"]["fieldOfView"] = 62.
    return camera, direction


def validate_frames(frames):
    ensure(frames and len(frames) <= 480 and 1 <= frames[0] and frames[-1] < 1476
           and all(b-a>=2 for a, b in zip(frames, frames[1:])), "帧序应递增，相隔至少两步，且位于航线内")


def script(frames):
    validate_frames(frames)
    steps = []
    for i in frames:
        # The validation pump consumes one command before drawing each frame.
        steps.append(dict(op="wait-until", name="engine.frameCount", equals=i-1, timeoutMs=60000))
        steps.append(dict(op="screenshot", label=f"view-{i:04d}"))
    steps.append(dict(op="assert", name="engine.screenshots", equals=len(frames)))
    return dict(schemaVersion=1, steps=steps)


def stage(run, current, frames, *, source_root=None):
    validate_frames(frames)
    reserve(run, 120+9*len(frames))
    current.mkdir(parents=True)
    project = current / "project"
    origin = source_root or SOURCE
    source = project_inputs(origin)
    shutil.copytree(origin / "assets", project / "assets")
    manifest = read(origin / "project.azureproject")
    manifest["startupScene"] = LEVEL
    write(project / "project.azureproject", manifest)
    return project, source


def capture(run, folder, player, variant, frames, width, coaxial=False):
    current = folder / variant
    project, source = stage(run, current, frames)
    level_path = project / "assets/underwater.azurelevel"
    level = read(level_path)
    if coaxial:
        camera, direction = coaxial_view(level)
    change(level, variant)
    write(level_path, level)
    route = replay(current, player, source, frames, width, script(frames), coaxial=coaxial)
    scripts = int(not coaxial) + int(variant != "school")
    ensure(route["activeScripts"] == scripts and route["fixedSteps"] == frames[-1]+2,
           "播放步数或脚本数异常")
    if coaxial:
        for frame in route["routeFrames"]:
            ray = np.subtract(frame["target"], frame["camera"])
            ensure(np.allclose(frame["camera"], camera, atol=1e-4) and
                   np.allclose(ray/np.linalg.norm(ray), direction, atol=1e-4), "同轴机位偏移")


def replay(current, player, source, frames, width, checks, *, coaxial=False, source_root=None,
           expected_scene="ocean-observatory"):
    project = current / "project"
    write(current / "steps.json", checks)
    write(current / "focus.json", dict(schemaVersion=1, actions=[dict(action="focus", focused=True, frame=0)]))
    count = frames[-1] + 3
    cmd = [player, "--project", project / "project.azureproject", "--headless",
           "--resource-root", current, "--save-root", current / "save", "--qa-camera", "scene",
           "--qa-light", "scene", "--game-actions", current / "focus.json",
           "--width", width, "--height", width*9//16, "--set", "runtime.maxFrameRate=0",
           "--fixed-frame-step", "--capture-fps", 60, "--smoke-frames", count,
           "--validation-script", current / "steps.json", "--validation-report", current / "validation.json",
           "--runtime-report", current / "runtime.json"]
    cmd = list(map(str, cmd))
    shaders = player.parent / "shaders"
    ensure((shaders / "water_resolve.frag.spv").is_file(), "需要与着色器同目录的 Player 构建")
    def inputs():
        return dict(player=digest(player), project=project_inputs(project),
                    shaders={p.name: digest(p) for p in sorted(shaders.glob("*.spv"))})

    snapshot = dict(inputs(), source=source, command=cmd, frames=frames, width=width, coaxial=coaxial)
    write(current / "inputs.json", snapshot)
    env = os.environ.copy()
    env["PATH"] = str(player.parent)+os.pathsep+env["PATH"]
    with (current / "player.log").open("wb") as stream:
        subprocess.run(cmd, cwd=current, stdout=stream, stderr=subprocess.STDOUT, env=env, check=True, timeout=125)
    log = (current / "player.log").read_text(encoding="utf8", errors="replace")
    ensure("Allocator after unload: buffers=0 images=0" in log and
           not any(v in log for v in ("SYNC-HAZARD", "Validation Error", "VUID-", "VK_ERROR_DEVICE_LOST")),
           "资源或同步异常")
    ensure(read(current / "validation.json")["passed"], "截图动作未完成")
    route = read(current / "runtime.json")
    ensure(route["scene"] == expected_scene and not route["scriptErrors"] and not route["presentationErrors"]
           and len(route["routeFrames"]) == count, "播放或相机帧数异常")
    ensure(all(snapshot[k] == v for k,v in inputs().items()) and source == project_inputs(source_root or SOURCE),
           "采集期间输入变化")
    files = sorted((current / "captures").glob("*.png"))
    ensure([p.name for p in files] == [f"view-{i:04d}.png" for i in frames], "截图缺帧")
    for path in files:
        with Image.open(path) as image:
            ensure(image.size == (width,width*9//16), "截图尺寸异常")
            image.verify()
    write(current / "checksums.json", {p.name: digest(p) for p in files})
    print(current.name, "frames", list(frames), flush=True)
    return route


def structure_error(errors, frame):
    """按实际相机投影，测量锚链、水下相机和标杆附近的同帧 RGB 误差。"""
    height, width = errors.shape[:2]
    eye = np.asarray(frame["camera"])
    forward = np.subtract(frame["target"], eye)
    forward /= np.linalg.norm(forward)
    right = np.cross(forward, [0,1,0])
    right /= np.linalg.norm(right)
    up = np.cross(right, forward)
    focal = height*.5/math.tan(.5*frame["viewFovRadians"])
    results = {}
    for name, x, z, radius in (("chain", .08, .04, .37), ("nearPost", 1.312, -.324, .48),
                                ("farPost", 2.60, .90, .39)):
        # Use the column from 7.2 to 10.2 m below the surface. Include
        # a small surrounding band to cover silhouette and chain motion.
        q = np.asarray([[x,y,z] for y in (-7.2, -10.2)])-eye
        depth = q @ forward
        if min(depth) <= 0:
            continue
        u = width*.5 + focal*(q @ right)/depth
        v = height*.5 - focal*(q @ up)/depth
        pad = math.ceil(radius*focal/min(depth))
        x0, x1 = max(0,math.floor(u.min())-pad), min(width,math.ceil(u.max())+pad)
        y0, y1 = max(0,math.floor(v.min())-pad), min(height,math.ceil(v.max())+pad)
        if x1 <= x0 or y1 <= y0:
            continue
        roi = errors[y0:y1, x0:x1]
        results[name] = dict(bounds=[x0,y0,x1,y1], mae=float(roi.mean()),
                             p99=float(np.quantile(roi,.99)), largest=int(roi.max()))
    return results


def review(folder, variants):
    ensure("shadow" in variants and len(variants) >= 2, "对照需要正常投影和至少一张变体")
    baseline = folder / "shadow"
    source = read(baseline / "inputs.json")
    route = read(baseline / "runtime.json")["routeFrames"]
    frames = source["frames"]
    validate_frames(frames)
    for name in variants:
        case = folder / name
        info = read(case / "inputs.json")
        ensure(all(info[k] == source[k] for k in ("source", "player", "shaders", "frames", "width", "coaxial")),
               f"{name} 源输入不一致")
        ensure(project_inputs(case / "project") == info["project"], "副本内容变化")
        ensure(all(value == source["project"].get(key) for key, value in info["project"].items()
                   if key != "assets/underwater.azurelevel") and info["project"].keys() == source["project"].keys(),
               f"{name} 非关卡资产或入口有变化")
        match_route(route, read(case / "runtime.json")["routeFrames"], name)
        expected = read(baseline / "project/assets/underwater.azurelevel")
        change(expected, name)
        ensure(read(case / "project/assets/underwater.azurelevel") == expected, f"{name} 超出对照范围")
        checksums = read(case / "checksums.json")
        ensure(set(checksums) == {f"view-{i:04d}.png" for i in frames}, f"{name} 对照帧不全")
        for file, check in checksums.items():
            ensure(digest(case / "captures" / file) == check, f"{name} 截图变化")
    results = {}
    for i in frames:
        def load(name):
            with Image.open(folder / name / "captures" / f"view-{i:04d}.png") as image:
                return np.asarray(image.convert("RGB"), dtype=np.int16)
        default = load("shadow")
        measurements = {}
        for variant in variants:
            if variant == "shadow":
                continue
            error = np.abs(default - load(variant))
            measurements[variant] = dict(mae=float(error.mean()), p99=float(np.quantile(error, .99)),
                                          largest=int(error.max()), changed=int(np.sum(error.max(axis=2)>2)))
            if variant == "reference" and not source["coaxial"]:
                measurements[variant]["structure"] = structure_error(error, route[i])
        results[i] = measurements
    for variant in variants:
        if variant not in ("shadow", "reference"):
            ensure(max(r[variant]["changed"] for r in results.values()) > 100, f"{variant} 对照没有可见变化")
    print(json.dumps(results, indent=2))
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("name")
    parser.add_argument("variants", choices=OPTIONS, nargs="+")
    parser.add_argument("--player", type=Path)
    parser.add_argument("--review", action="store_true")
    parser.add_argument("--coaxial", action="store_true", help="沿固定探照灯的光轴朝前取景")
    parser.add_argument("--frames", type=int, nargs="+", default=DEFAULT_FRAMES)
    parser.add_argument("--width", type=int, choices=[640, 960, 1280, 1920], default=1920)
    args = parser.parse_args()
    ensure(bool(args.name) and args.name not in (".","..") and Path(args.name).name == args.name, "任务目录名无效")
    run = args.run.resolve()
    folder = run / args.name
    if args.review:
        review(folder, args.variants)
    else:
        if not args.player:
            parser.error("采集需要 --player")
        for variant in args.variants:
            capture(run, folder, args.player.resolve(), variant, args.frames, args.width, args.coaxial)


if __name__ == "__main__":
    main()
