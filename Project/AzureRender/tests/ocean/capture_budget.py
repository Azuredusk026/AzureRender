"""在独立工程中采集海天场景的整帧、分通道或同步验证记录。"""
import argparse
from contextlib import nullcontext
import os
from pathlib import Path
import shutil
import subprocess
import sys

from check_frame_budget import FRAMES, WARMUP, evaluate, require

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
from gpu_environment import DEFAULT_POLICY, RunEnvironmentMonitor, environment_errors, wait_and_record
from observatory_film import LEVEL, inputs, read, write
from ocean_showcase import reserve

VIEWS = {"sea": "OceanClouds", "buoy": "OceanCloudsMesh", "coast": "OceanCoast", "orbit": "OceanCoast",
         "station": "Observatory", "dive": "Observatory"}
ORBIT = "d17648bf9490be2b67c5b1b1897498132a38fcde496d137d1f690bad1d09d3d9"


def configure(view, project):
    """只改写隔离副本。水下两次测试的太阳、波浪、灯光与模拟时刻一致。"""
    settings = project / "project.azureproject"
    manifest = read(settings)
    actions = [dict(action="focus", focused=True, frame=0)]
    if view == "orbit":
        manifest["runtime"]["systems"] = [dict(id="camera", config=dict(mode="orbit", target=[-3, 1, 3]))]
        path = project / "assets/coast.azurelevel"
        scene = read(path)
        scene["nodes"] = [n for n in scene["nodes"] if n["id"] != "camera"]
        write(path, scene)
        actions.extend(dict(action="camera", frame=i, x=.5, y=0., scroll=0.) for i in range(1, FRAMES))
    elif VIEWS[view] == "Observatory":
        require(manifest["startupScene"] == "assets:/ocean.azurelevel", "源项目应从水上启动")
        manifest["startupScene"] = LEVEL
        path = project / "assets/dive.lua"
        script = path.read_text(encoding="utf8")
        require(script.count("local elapsed = -0.6") == script.count("local view = spline(elapsed)") == 1,
                "下潜脚本的时间或视点接口已变化")
        script = script.replace("local elapsed = -0.6", "local elapsed = 10.0")
        if view == "station":
            script = script.replace("local view = spline(elapsed)", "local view = spline(16.3)")
        path.write_text(script, encoding="utf8")
    if view in ("orbit", "station", "dive"):
        write(settings, manifest)
    return actions


def check_view(runtime, view, count):
    rows = runtime["routeFrames"]
    require(len(rows) == count and runtime["fixedSteps"] == count - 1 and not runtime["replayDelayedFrames"]
            and not runtime["scriptErrors"] and not runtime["presentationErrors"], "回放不完整")
    require(runtime["replayedActions"] == (count if view == "orbit" else 1), "动作数量不符")
    scene = {"OceanClouds": "ocean-clouds", "OceanCloudsMesh": "ocean-clouds-buoy",
             "OceanCoast": "ocean-coast", "Observatory": "ocean-observatory"}[VIEWS[view]]
    require(runtime["scene"] == scene and runtime["activeScripts"] == (2 if VIEWS[view] == "Observatory" else 0),
            "场景或脚本不符")
    scale = runtime["sceneUpscaling"]
    require(scale["path"] == "native" and not scale["enabled"] and scale["scalePercent"] == 100
            and (scale["renderWidth"], scale["renderHeight"]) == (1920, 1080), "场景分辨率不是原生 1080p")
    for i, row in enumerate(rows, 1):
        require(row["frame"] == i and not any(row[k] for k in ("loading", "loadError", "scriptErrors",
                "presentationErrors")), f"第 {i} 帧发生加载或脚本错误")
    scored = rows[WARMUP:] if count == FRAMES else rows[2:]
    poses = {(tuple(r["camera"]), tuple(r["target"]), r["viewFovRadians"]) for r in scored}
    require(len(poses) == (len(scored) if view in ("orbit", "dive") else 1), "固定或连续机位条件不符")
    return len(poses)


def capture(run, name, view, kind, player, coast=None, timeout=45, headroom=None):
    require(name and name not in (".", "..") and name == Path(name).name, "组名无效")
    reserve(run, 116)
    root = run / name / view
    root.mkdir(parents=True)
    label = VIEWS[view]
    source = ENGINE / "projects" / ("OceanCloudsMesh" if label == "Observatory" else label)
    project = root / "project"
    if label == "OceanCoast" and coast is None:
        subprocess.run([sys.executable, "-B", str(source / "generate.py"), "--weathered-rocks",
                        "--stage", str(project)], check=True)
    else:
        if label == "OceanCoast":
            source = coast
            require((source / "assets/shore.gltf").is_file(), "近岸复拍需要完整底床工程")
        shutil.copytree(source / "assets", project / "assets")
        shutil.copyfile(source / "project.azureproject", project / "project.azureproject")
    sync = kind == "sync"
    count = 120 if sync else FRAMES
    actions = configure(view, project)
    write(root / "actions.json", dict(schemaVersion=1, actions=actions[:count]))
    cmd = [player, "--project", project / "project.azureproject", "--headless", "--resource-root", root,
           "--width", 1920, "--height", 1080, "--set", "runtime.maxFrameRate=0", "--qa-camera", "scene",
           "--qa-light", "scene", "--fixed-frame-step", "--capture-fps", 60, "--save-root", root / "save",
           "--game-actions", root / "actions.json", "--runtime-report", root / "runtime.json",
           "--smoke-frames", count]
    env = {k: v for k, v in os.environ.items() if not k.startswith(("VK_", "AZURERENDER_"))}
    env["PATH"] = str(player.parent) + os.pathsep + env["PATH"]
    if sync:
        env.update(VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LAYER_VALIDATE_SYNC="1",
                   VK_LAYER_SYNCVAL_SUBMIT_TIME_VALIDATION="1", VK_LAYER_REPORT_FLAGS="error,warn,info",
                   VK_LOADER_DEBUG="error,layer")
    else:
        cmd += ["--gpu-pass-timing" if kind == "profile" else "--gpu-timing",
                "--gpu-timing-output", root / "timing.json"]
    cmd = list(map(str, cmd))
    initial = inputs(player, project, source)
    write(root / "inputs.json", dict(**initial, command=cmd, view=view, kind=kind,
                                      layers={k: v for k, v in env.items() if k.startswith("VK_")}))
    device = root / "environment.json"
    if not sync:
        margin = DEFAULT_POLICY["startHeadroom"]
        if headroom is not None:
            require(headroom >= margin, "启动温度余量不可低于设备环境基准")
            margin = headroom
        evidence = wait_and_record(device, timeout=timeout, policy=dict(startHeadroom=margin))
    with nullcontext() if sync else RunEnvironmentMonitor(evidence, path=device, interval=1):
        with (root / "player.log").open("wb") as log:
            subprocess.run(cmd, env=env, cwd=root, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=80)
    log = (root / "player.log").read_text(encoding="utf8", errors="replace")
    require("Allocator after unload: buffers=0 images=0" in log and not any(k in log for k in
            ("VUID-", "SYNC-HAZARD", "Validation Error", "Validation Warning", "VK_ERROR_DEVICE_LOST")),
            "同步错误或未释放资源")
    require(initial == inputs(player, project, source), "测试期间输入变化")
    poses = check_view(read(root / "runtime.json"), view, count)
    if sync:
        require("Current Enables: VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in log,
                "同步验证未开启")
        print(view, "sync", count, "frames,", poses, "poses, buffers=0 images=0")
        return
    result = evaluate(root / "timing.json", label, profile=kind == "profile", orbit=view == "orbit")
    if view == "orbit":
        require(result["track"] == ORBIT, "近岸运动轨迹与预先登记的摘要不同")
    errors = environment_errors(evidence)
    result.update(view=view, poses=poses, environmentErrors=errors,
                  accepted=not errors and kind == "whole" and result["withinBudget"])
    write(root / "summary.json", result)
    print(view, kind, "poses", poses, "CPU", result["cpuWorkP95Ms"], "GPU", result["gpuP95Ms"],
          "withinBudget", result["withinBudget"], "environmentErrors", errors, flush=True)
    if kind == "profile":
        print("passes", len(result["passes"]), {k: round(v["p95Ms"], 4) for k, v in result["passes"].items()})
    require(not errors, "设备环境未通过，保留本次测量供排查")
    require(kind != "whole" or result["withinBudget"], "整帧超出预算，保留本次测量供排查")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("name", help="受管目录内的新组名")
    parser.add_argument("view", choices=VIEWS)
    parser.add_argument("kind", choices=("whole", "profile", "sync"))
    parser.add_argument("--player", required=True, type=Path)
    parser.add_argument("--coast", type=Path, help="已生成风化礁石的独立工程目录")
    parser.add_argument("--timeout", default=45, type=int, help="等待空闲窗口的秒数")
    parser.add_argument("--headroom", type=int, help="提高启动时所需温度余量，单位为摄氏度")
    args = parser.parse_args()
    capture(args.run.resolve(), args.name, args.view, args.kind, args.player.resolve(),
            args.coast.resolve() if args.coast else None, args.timeout, args.headroom)
