"""在独立工程中复拍标板、下潜、出水和浪头过镜的诊断序列。"""
import argparse
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys

from check_water import crossing, ensure, markers

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from ocean_showcase import reserve
from observatory_film import inputs

CASES = {"markers": (960, 8), "lagoon": (960, 8), "down": (320, 528), "rise": (320, 498), "wave": (320, 488)}


def write(path, data):
    path.write_text(json.dumps(data, ensure_ascii=False, indent=2)+"\n", encoding="utf8")


def prepare(folder, case):
    source = ROOT / "projects/OceanCloudsMesh"
    project = folder / "project"
    assets = project / "assets"
    shutil.copytree(source / "assets", assets)
    config = json.loads((source / "project.azureproject").read_bytes())
    config["startupScene"] = "assets:/underwater.azurelevel"
    write(project / "project.azureproject", config)
    path = assets / "underwater.azurelevel"
    scene = json.loads(path.read_bytes())
    nodes = {n["id"]: n["components"] for n in scene["nodes"]}
    medium = nodes["ocean"]["azure.water-medium"]
    medium["data"].update(enabled=True, diagnostic=2)
    pose = ()
    if case in ("markers", "lagoon"):
        # 在同一组标板上独立测量介质默认值和当前工程的均匀水体。
        profile = {} if case == "markers" else {
            k: medium["data"][k] for k in ("absorptionPerMeter", "scatteringPerMeter")}
        medium["data"] = dict(enabled=True, diagnostic=3, **profile)
        scene["renderSettings"].update(toneMapping=False, saturation=1, contrast=1, exposure=0,
                                       bloomEnabled=False, antiAliasing=0)
        pose = (12,-10,5,12,-10,-1,48)
    elif case == "wave":
        pose = (0,0,3.2,0,0,0,55)
    elif case == "rise":
        lua = assets / "dive.lua"
        script = lua.read_text(encoding="utf8")
        ensure("local elapsed = -0.6" in script and "elapsed = elapsed + dt" in script, "脚本时钟契约变化")
        # Start on the last authored key within the first eight seconds.
        # Use its actual pose for the frame before the first Lua update.
        keys = script.split("local keys = {", 1)[1].split("\n}", 1)[0]
        rows = [tuple(map(float, row.split("{")[1].split("}")[0].split(",")))
                for row in keys.splitlines() if row.lstrip().startswith("{")]
        t, px, py, pz, tx, ty, tz, fov = max(row for row in rows if 6.5 <= row[0] <= 8.)
        script = script.replace("local elapsed = -0.6", f"local elapsed = {t}")
        lua.write_text(script.replace("elapsed = elapsed + dt", "elapsed = elapsed - dt"), encoding="utf8")
        x, y, z = tx-px, ty-py, tz-pz
        pitch, yaw = math.atan2(-y,-z), math.asin(-x/math.hypot(x,y,z))
        roll = math.atan2(-math.sin(pitch)*math.sin(yaw), math.cos(pitch))
        camera = nodes["camera"]
        camera["azure.camera"]["data"]["fieldOfView"] = fov
        camera["azure.transform"]["data"].update(translation=[px,py,pz],
                                                   rotation=[math.degrees(v) for v in (pitch,yaw,roll)])
    write(path, scene)
    write(folder / "actions.json", dict(schemaVersion=1, actions=[dict(frame=0, action="focus", focused=True)]))
    return project, pose


def run_case(run, folder, case, player, resources):
    width, count = CASES[case]
    reserve(run, 120 + math.ceil(width*width*9/16*4*count/2**20))
    folder.mkdir()
    project, pose = prepare(folder, case)
    cmd = [player, "--project", project / "project.azureproject", "--headless", "--resource-root", resources,
           "--qa-camera", "scene", "--qa-light", "scene", "--fixed-frame-step", "--capture-fps", 60,
           "--width", width, "--height", width*9//16, "--set", "runtime.maxFrameRate=0",
           "--save-root", folder / "save", "--game-actions", folder / "actions.json",
           "--runtime-report", folder / "runtime.json", "--capture-dir", folder / "frames",
           "--capture-frames", count]
    if pose:
        cmd.extend(["--qa-camera-pose", *pose])
    cmd = list(map(str, cmd))
    env = os.environ.copy()
    env["PATH"] = str(player.parent)+os.pathsep+env["PATH"]
    env.setdefault("AZURERENDER_CAPTURE_WRITERS", "4")
    source = ROOT / "projects/OceanCloudsMesh"
    frozen = inputs(player, project, source)
    write(folder / "inputs.json", dict(command=cmd, **frozen))
    with (folder / "player.log").open("wb") as stream:
        subprocess.run(cmd, env=env, cwd=folder, stdout=stream, stderr=subprocess.STDOUT, timeout=110, check=True)
    log = (folder / "player.log").read_text(encoding="utf8", errors="replace")
    ensure("Allocator after unload: buffers=0 images=0" in log and
           not any(word in log for word in ("VUID-", "SYNC-HAZARD", "Validation Error")), "资源或同步检查失败")
    ensure(inputs(player, project, source) == frozen, "实拍期间输入变化")
    result = markers(folder, case) if case in ("markers", "lagoon") else crossing(folder, case)
    write(folder / "measurement.json", result)
    print(json.dumps(result, ensure_ascii=False), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("cases", nargs="+", choices=CASES)
    parser.add_argument("--player", type=Path, required=True)
    parser.add_argument("--resources", type=Path, required=True)
    args = parser.parse_args()
    for case in args.cases:
        run_case(args.run.resolve(), args.run.resolve() / ("water-"+case),
                 case, args.player.resolve(), args.resources.resolve())
