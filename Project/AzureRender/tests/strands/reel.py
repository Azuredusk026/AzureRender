"""用试玩工程的演示键驱动 Player 录制与完整解码。每次录制创建独立目录。"""
from pathlib import Path
import argparse
import json
import shutil
import subprocess
import sys

ENGINE = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ENGINE / "tools"))
from ocean_showcase import Shot, check_capture, digest, encode_options, ffmpeg, project_inputs, reserve, verify_movie
from stream_capture import pipe_command, record, require, write

SOURCE = ENGINE / "projects/ember-grove"
SHOT = Shot("ember-grove", "ember-grove", 0, 1440, 36, fps=60)
SAMPLES = (0, 66, 168, 252, 306, 389, 462, 538, 595, 672, 749, 826, 924, 1018, 1092, 1192, 1255, 1312, 1387)


def inputs(player, source):
    shaders = player.parent / "shaders"
    if not shaders.is_dir():
        shaders = player.parent.parent / "share/AzureRender/shaders"
    require((shaders / "strand_ribbon.vert.spv").is_file(), "Player 缺少毛发着色器")
    return dict(player=digest(player), project=project_inputs(source),
                shaders={f.name: digest(f) for f in sorted(shaders.glob("*.spv"))},
                libraries={f.name: digest(f) for f in sorted(player.parent.glob("*.dll"))})


def prepare(folder, source, shot):
    project = folder / "project"
    shutil.copytree(source / "assets", project / "assets")
    shutil.copyfile(source / "project.azureproject", project / "project.azureproject")
    require(project_inputs(project) == project_inputs(source), "工程副本与源工程不同")
    manifest = json.loads((project / "project.azureproject").read_bytes())
    bindings = manifest["runtime"]["input"]
    actions = [dict(frame=0, action="focus", focused=True)]
    # Enter the clean viewport first. The end of a tour restores the user's previous
    # overlay preference even if the last simulation tick lands on the end marker.
    for first, action in ((2, "hide"), (shot.warmup, "play")):
        for i in range(2):
            actions.append(dict(frame=first+i, action="key", key=bindings[action][0], down=i==0))
    write(folder / "actions.json", dict(schemaVersion=1, actions=actions))


def capture(folder, source, player, shot, rate, warm=None):
    fingerprint = inputs(player, source)
    prepare(folder, source, shot)
    if warm is not None:
        # Reuse only the driver's cache from a completed capture of this exact scene and runtime.
        reference = json.loads((warm / "inputs.json").read_bytes())
        require(all(reference[k] == value for k, value in fingerprint.items()),
                "预热机位与录制使用了不同的 Player、工程或着色器")
        require(json.loads((warm / "validation.json").read_bytes())["passed"], "预热机位未通过检查")
        relative = Path("project/.azure/cache/vulkan")
        binaries = list((warm / relative).glob("*.azpc"))
        require(len(binaries) == 1 and binaries[0].stat().st_size <= 96 * 2**20, "预热需要一份有效的管线缓存")
        (folder / relative).mkdir(parents=True)
        target = folder / relative / binaries[0].name
        shutil.copyfile(binaries[0], target)
        require(digest(binaries[0]) == digest(target), "缓存复制失败")
        write(folder/"prewarm.json",dict(plates=warm.parent.name,cache=target.name,sha256=digest(target)))
    cmd = list(map(str, [
        player, "--project", folder / "project/project.azureproject", "--headless", "--resource-root", folder,
        "--save-root", folder / "save", "--runtime-report", folder / "runtime.json",
        "--width", 1920, "--height", 1080, "--set", f"runtime.maxFrameRate={rate}",
        "--qa-camera", "scene", "--qa-light", "scene", "--fixed-frame-step", "--capture-fps", shot.fps,
        "--game-actions", folder / "actions.json", "--capture-dir", folder / "frames",
        "--capture-frames", shot.frames+shot.warmup, "--render-graph-output", folder / "graph.json"]))
    encoder = pipe_command(ffmpeg(), folder / "EmberGrove.mp4", shot.fps, encode_options(shot, bt709=True))
    write(folder / "inputs.json", fingerprint)
    write(folder / "commands.json", dict(player=cmd, encoder=encoder, png="store", writers=4))
    keys = record(folder, shot, cmd, encoder, [shot.warmup+j for j in SAMPLES])
    log = (folder / "player.log").read_text(encoding="utf-8", errors="replace")
    require("PNG sequence compression: store" in log and "Allocator after unload: buffers=0 images=0" in log and
            not any(s in log for s in ("VUID-", "SYNC-HAZARD", "Validation Error", "VK_ERROR_DEVICE_LOST")),
            "采集过程或资源回收异常")
    manifest = json.loads((folder / "frames/capture_manifest.json").read_bytes())
    check_capture(shot, manifest)
    report = json.loads((folder / "runtime.json").read_bytes())
    require(manifest["qaLight"] == "scene" and report["replayedActions"] == 5, "镜头动作或灯光错误")
    require(report["scene"] == "ember-grove" and not report["scriptErrors"] and not report["presentationErrors"],
            "工程脚本或表现层异常")
    require(manifest["temporalRequested"] and not manifest["temporalFallback"]
            and manifest["temporalHistorySubmission"] >= shot.frames, "实拍期间时序重建异常")
    require(inputs(player, source) == fingerprint, "采集期间工程或运行时有变化")
    require(project_inputs(folder / "project") == fingerprint["project"], "采集期间工程副本有变化")
    write(folder / "capture.json", dict(shot=shot.record(), retained=keys, nativeFrames=shot.frames))


def picture_quality(folder, shot, retained):
    """比较同帧原图与解码视频的显示亮度及各通道平均偏移。"""
    import numpy as np
    from PIL import Image
    indices=sorted(int(Path(name).stem.split("_")[1])-shot.warmup for name in retained)
    require(indices[0]==0 and indices[-1]==shot.frames-1,"首尾关键帧缺失")
    keep="+".join(f"eq(n\\,{index})" for index in indices)
    decoder=[ffmpeg(),"-nostdin","-v","error","-xerror","-threads","4","-i",str(folder/"EmberGrove.mp4"),
             "-an","-vf","select="+keep,"-fps_mode","passthrough","-pix_fmt","rgb24","-f","rawvideo","pipe:1"]
    scan=subprocess.run(decoder,stdout=subprocess.PIPE,check=True,timeout=90)
    frames=np.frombuffer(scan.stdout,dtype=np.uint8).reshape((len(indices),1080,1920,3))
    values=[]
    for index,frame in zip(indices,frames,strict=True):
        with Image.open(folder/"frames"/f"frame_{index+shot.warmup:06d}.png") as png:
            rgb=np.asarray(png)[...,:3].astype(np.float32)
        diff=frame-rgb
        delta=diff[...,0]*.2126+diff[...,1]*.7152+diff[...,2]*.0722
        psnr=10*np.log10(255.0**2/max(1e-10,float(np.mean(delta**2))))
        values.append(dict(frame=index,lumaPSNR=float(psnr),meanAbsoluteLuma=float(np.mean(np.abs(delta))),
                           rgbBias=[float(diff[...,i].mean()) for i in range(3)]))
    return values


def continuity(folder, shot):
    """定位相邻画面变化最大的帧，复看转场和可能的单帧闪烁。"""
    import numpy as np
    width, height = 320, 180
    command = [ffmpeg(), "-nostdin", "-v", "error", "-xerror", "-threads", "4",
               "-i", str(folder / "EmberGrove.mp4"), "-an", "-vf", f"scale={width}:{height}:flags=area",
               "-fps_mode", "passthrough", "-pix_fmt", "gray", "-f", "rawvideo", "pipe:1"]
    raw = subprocess.run(command, stdout=subprocess.PIPE, check=True, timeout=90)
    frames = np.frombuffer(raw.stdout, dtype=np.uint8).reshape(shot.frames, height, width)
    levels = frames.mean(axis=(1, 2))
    require(np.all((levels > 1) & (levels < 254)), "发现接近全黑或全白的帧")
    deltas = np.asarray([np.abs(b.astype(np.int16) - a).mean() for a, b in zip(frames, frames[1:])])
    peaks = sorted(np.argsort(deltas)[-8:])
    return dict(size=[width, height], pairs=len(deltas), minMean=float(levels.min()), maxMean=float(levels.max()),
                medianChange=float(np.median(deltas)), p95Change=float(np.percentile(deltas, 95)),
                largestChanges=[dict(frame=int(i)+1, meanAbsoluteLuma=float(deltas[i])) for i in peaks])


def check_brand(folder, shot):
    """逐帧检查试玩栏左上角的橙色竖线，覆盖演示退出时的单帧回跳。"""
    import numpy as np
    command = [ffmpeg(), "-nostdin", "-v", "error", "-xerror", "-threads", "4",
               "-i", str(folder / "EmberGrove.mp4"), "-an", "-vf", "crop=20:78:68:56",
               "-fps_mode", "passthrough", "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1"]
    raw = subprocess.run(command, stdout=subprocess.PIPE, check=True, timeout=90)
    band = np.frombuffer(raw.stdout, dtype=np.uint8).reshape(shot.frames, 78, 20, 3).astype(np.int16)
    # Compression can shift saturated text edges. Require a long vertical run
    # of warm pixels within the known bounds of the 1920 x 1080 title mark.
    red, green, blue = band[...,0], band[...,1], band[...,2]
    amber = (red > 184) & (red-green > 21) & (green-blue > 25) & (green > 115)
    heights = amber.sum(axis=1).max(axis=1)
    return dict(frames=shot.frames, peak=int(heights.max()), found=np.flatnonzero(heights>=44).tolist())


def verify(folder):
    meta = json.loads((folder / "capture.json").read_bytes())
    shot = Shot(**meta["shot"])
    hashes = json.loads((folder / "png-sha256.json").read_bytes())
    require(len(hashes) == shot.frames + shot.warmup and len(set(hashes[shot.warmup:])) == shot.frames,
            "原图缺失或重复")
    for name in meta["retained"]:
        index = int(Path(name).stem.split("_")[1])
        require(digest(folder / "frames" / name) == hashes[index], "关键帧发生变化")
    result = verify_movie(folder / "EmberGrove.mp4", [shot])
    result["keyframes"]=picture_quality(folder,shot,meta["retained"])
    result["continuity"]=continuity(folder,shot)
    result["overlay"]=check_brand(folder,shot)
    write(folder / "verified.json", result)
    print(json.dumps(result, ensure_ascii=False))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", type=Path, required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--player", type=Path, default=ENGINE / "build/ninja-msvc-release/AzurePlayer.exe")
    parser.add_argument("--source", type=Path, default=SOURCE)
    parser.add_argument("--rate", type=int, default=16, choices=range(12, 19))
    parser.add_argument("--warm-from", help="沿用相同运行时和工程的已验收原图组的本机图形管线缓存")
    parser.add_argument("--pilot", action="store_true")
    parser.add_argument("--verify", action="store_true")
    args = parser.parse_args()
    run = args.run.resolve()
    require(run.parent == (ENGINE / "build/runs").resolve() and (run / "budget.json").is_file(), "请指定受管任务")
    folder = (run / "reel" / args.name).resolve()
    require(folder.parent == run / "reel", "请使用独立目录名")
    if args.verify:
        verify(folder)
        return
    reserve(run, 768)
    folder.mkdir(parents=True)
    shot = SHOT if not args.pilot else Shot("pilot", SHOT.project, 0, 120, SHOT.warmup, fps=60)
    warm=None
    if args.warm_from:
        warm=(run/"plates"/args.warm_from/"final").resolve()
        require(warm.parent.parent==run/"plates","机位组必须属于当前受管任务")
    capture(folder, args.source.resolve(), args.player.resolve(), shot, args.rate, warm)


if __name__ == "__main__":
    main()
