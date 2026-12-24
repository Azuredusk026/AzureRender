"""使用独立正交雾室核对光锥、图集阴影、消光和分辨率切换。"""
import argparse
import json
import math
import os
from pathlib import Path
import subprocess
import sys

import numpy as np
from PIL import Image

from check_water import ensure, linear

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
from native_render.light_lab import generate
from ocean_showcase import reserve, digest

MODES = ("unlit", "surface", "clear", "shadow", "reference", "missing")
W, H = 768, 512


def component(name, **fields):
    return dict(type=name, version=1, data=fields)


def prepare(project, mode):
    generate(project, "spot")
    path = project / "level.azurelevel"
    scene = json.loads(path.read_bytes())
    scene["renderSettings"].update(schemaVersion=20, pipelineId="character",
                                   featureIds=["environment.water-medium"],
                                   saturation=1., contrast=1., exposure=0.)
    light = scene["lights"][0]
    light.update(intensity=0. if mode == "unlit" else 42., radius=6., color=[1., 1., 1.])
    light["shape"].update(direction=[1., 0., 0.], innerCone=.26, outerCone=.39, falloff="smooth-inverse-square")
    nodes = {n["id"]: n for n in scene["nodes"]}
    nodes["camera"]["components"]["azure.camera"]["data"]["orthographicHeight"] = 4.
    lamp = nodes["light"]["components"]
    lamp["azure.transform"]["data"]["translation"] = [-2.25, 0., 1.8]
    lamp["azure.object-shadow"] = component("azure.object-shadow", enabled=mode != "missing",
                                             normalBias=.002, lightBias=.001, atlasPage=8)
    # The thin vertical baffle is edge-on to the camera. Its shadow
    # reaches the image centre, while the baffle itself stays to the left.
    scene["nodes"].append(dict(id="baffle", resourceId="plane", components={
        "azure.transform": component("azure.transform", translation=[-1.2, 0., 1.8],
                                     rotation=[0., -90., 0.], scale=[.17, .025, .1])}))
    scene["nodes"].append(dict(id="fog", components={
        "azure.water-medium": component("azure.water-medium", enabled=True, boundedByOcean=False,
            absorptionPerMeter=[.02]*3, scatteringPerMeter=[.10]*3, ambientRadiance=[0.]*3,
            maxDistanceMeters=8., sunScatter=0., spotScatter=0. if mode == "surface" else 1.,
            spotAnisotropy=0., volumeShadows=mode != "clear",
            lightSteps=64 if mode == "reference" else 16, fullResolution=mode == "reference", diagnostic=5)}))
    path.write_text(json.dumps(scene, indent=2) + "\n", encoding="utf8")


def run(player, resources, folder, mode):
    root = folder / mode
    project = root / "lab"
    prepare(project, mode)
    args = [player, "--project", project / "lab.azureproject", "--resource-root", resources,
            "--save-root", root / "save", "--headless", "--fixed-frame-step", "--capture-fps", "60",
            "--qa-camera", "scene", "--qa-light", "scene", "--width", str(W), "--height", str(H),
            "--capture-dir", root / "frames", "--capture-frames", "4",
            "--gpu-pass-timing", "--gpu-timing-output", root / "timing.json"]
    env = os.environ.copy()
    if mode == "shadow":
        env.update(VK_LAYER_SYNCVAL_SUBMIT_TIME_VALIDATION="1", VK_LAYER_REPORT_FLAGS="error,warn,info",
                   VK_INSTANCE_LAYERS="VK_LAYER_KHRONOS_validation", VK_LAYER_VALIDATE_SYNC="1",
                   VK_LOADER_DEBUG="error,layer")
    with (root / "player.log").open("wb") as stream:
        subprocess.run([str(v) for v in args], env=env, cwd=root, stdout=stream,
                       stderr=subprocess.STDOUT, timeout=90, check=True)


def expected(x, y):
    # Independent uniform-step integration along the orthographic eye ray.
    z = 5. - (np.arange(16384) + .5) * (5./16384)
    dx = x + 2.25
    d2 = dx*dx + y*y + (z-1.8)**2
    d = np.sqrt(d2)
    cone = np.clip((dx/d-math.cos(.39))/(math.cos(.26)-math.cos(.39)), 0., 1.)**2
    gain = np.maximum(1.-(d2/36.)**2, 0.)**2 / (1.+d2)
    return float(5.*np.mean(42.*.1*cone*gain*np.exp(-.12*(d+5.-z))/(4.*math.pi)))


def verify(folder):
    pictures = {}
    for mode in MODES:
        root = folder / mode
        report = json.loads((root / "frames/capture_manifest.json").read_bytes())
        ensure(report["objectShadowPages"] == int(mode != "missing"), f"{mode} 投影图块数量异常")
        ensure(not report["gradeSettings"]["toneMappingEnabled"] and not report["bloomSettings"]["enabled"],
               f"{mode} 采样含有显示映射")
        log = (root / "player.log").read_text(encoding="utf8", errors="replace")
        ensure("Allocator after unload: buffers=0 images=0" in log and
               not any(key in log for key in ("VUID-", "SYNC-HAZARD", "Validation Error")), f"{mode} 卸载或同步失败")
        if mode == "shadow":
            ensure("Current Enables: VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" in log,
                   "未开启同步验证")
        if mode == "missing":
            ensure(log.count("Volumetric spot disabled") == 1, "缺少灯光投影时应抑制该灯并报告一次")
        passes = json.loads((root / "timing.passes.jsonl").read_text().splitlines()[-1])["passes"]
        names = {v["name"] for v in passes}
        ensure("water.path" in names and not any(n.startswith("ocean.") for n in names), "独立雾室依赖错误")
        ensure(("water.single-scatter" in names) == (mode in ("clear", "shadow", "reference")),
               f"{mode} 体积光通道有误")
        with Image.open(root / "frames/frame_000003.png") as image:
            ensure(image.size == (W, H), "雾室分辨率不符")
            pictures[mode] = linear(np.asarray(image)[:, :, :3]).mean(axis=2)
    for name in ("unlit", "surface", "missing"):
        ensure(pictures[name].max() < .001, f"{name} 存在额外体积光")
    clear, shadow, reference = [pictures[name] for name in ("clear", "shadow", "reference")]
    core = np.s_[249:263, 490:534]
    adjacent = np.s_[185:202, 490:534]
    lit = float(clear[core].mean())
    shade = float(shadow[core].mean())
    neighbour = float(shadow[adjacent].mean())
    ensure(lit > .004 and neighbour > .004, "光锥在遮挡前或相邻亮区不可见")
    ensure(shade < .05 * min(lit, neighbour), "完全遮挡区漏光")
    error = abs(reference-shadow)
    # Include both edges of the baffle shadow. Ignore the near-emitter
    # silhouette in this metric and inspect it separately in the image.
    roi = np.s_[96:416, 240:720]
    mean_error = float(error[roi].mean())
    p99 = float(np.quantile(error[roi], .99))
    ensure(mean_error < .002 and p99 < .012, "半分辨率重建偏离参考")
    theoretical = expected((512.5-W/2)*4/H, (H/2-256.5)*4/H)
    ensure(abs(theoretical-float(clear[254:258, 510:514].mean())) < .002, "独立光路积分误差过大")
    return dict(unoccluded=lit, fullyOccluded=shade, adjacent=neighbour,
                leakRatio=shade/min(lit, neighbour), numerical=theoretical,
                meanError=mean_error, p99Error=p99)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--player", type=Path)
    parser.add_argument("--resources", type=Path)
    parser.add_argument("--name", default="air-lab")
    parser.add_argument("--verify-only", action="store_true")
    args = parser.parse_args()
    ensure(args.name not in (".", "..") and args.name == Path(args.name).name, "需要任务内目录名")
    folder = args.run.resolve() / args.name
    if not args.verify_only:
        if not args.player or not args.resources:
            parser.error("拍摄需要 --player 和 --resources")
        reserve(args.run.resolve(), 140)
        folder.mkdir()
        key = digest(args.player)
        for mode in MODES:
            run(args.player.resolve(), args.resources.resolve(), folder, mode)
        ensure(key == digest(args.player), "测试期间程序输入有变化")
    print(json.dumps(verify(folder), indent=2))


if __name__ == "__main__":
    main()
