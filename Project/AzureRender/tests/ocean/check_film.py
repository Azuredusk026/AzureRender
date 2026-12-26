"""核对观测站影片的输入摘要、原速时间戳、相机、逐帧亮度和原生关键帧。"""
from hashlib import sha256
import argparse
import json
import math
from pathlib import Path
import re
import subprocess
import sys
import tempfile

import cv2
import numpy as np
from PIL import Image

sys.path.insert(0,str(Path(__file__).resolve().parents[2] / "tools"))
from capture_waterline import WATERLINE, controls as waterline_controls
from observatory_film import DIVE, KEYS, LEVEL, check_capture, digest, ffmpeg, project_inputs, read, require, trajectory, write


def verify_times(text, count, *, frame_size=(1920, 1080)):
    # Use the demuxer's original time base. A rounded frame rate alone
    # cannot distinguish a duplicated timestamp from a missing timestamp.
    unit = re.search(r"(?m)^#tb 0:\s*(\d+)/(\d+)",text)
    require(unit is not None, "视频缺少时间基")
    num, den = map(int,unit.groups())
    require(num>0 and den>0, "时间基无效")
    hashes = []
    for row in text.splitlines():
        if not row.strip() or row.startswith("#"):
            continue
        fields = row.split(",")
        require(len(fields)==6, "帧摘要列数不符")
        track, dts, pts, duration, size = map(int,fields[:5])
        i = len(hashes)
        require(track==0 and pts==dts and pts*num*60==i*den and duration*num*60==den,
                f"第 {i} 帧时间戳不连续")
        require(size==frame_size[0]*frame_size[1]*3//2, f"第 {i} 帧的 YUV 4:2:0 字节数不符")
        key = fields[5].strip()
        require(re.fullmatch("[a-f0-9]{64}",key), "解码帧摘要无效")
        hashes.append(key)
    require(len(hashes)==len(set(hashes))==count, "解码帧数不足、超长或存在重复帧")
    return dict(timeBase=[num,den],frames=count,seconds=count/60,
                decoded=sha256("".join(hashes).encode("ascii")).hexdigest())


def camera_acceleration(views, fps):
    """检查连续下潜的速度变化，包含从预热进入正片时的第一对步长。"""
    eyes = np.asarray([sample["camera"] for sample in views], dtype=float)
    require(len(eyes) >= 3 and fps > 0, "相机记录或采样频率不符")
    peak = float(np.max(np.linalg.norm(np.diff(eyes, n=2, axis=0), axis=1)) * fps**2)
    require(peak < 12., "正片相机起步或转向过急")
    return peak


def check_framing(views, ior, fps):
    """按平均水面计时，按相机与临界角检查平静水面折射锥的取景余量。"""
    require(len(views) >= fps and 1. < ior <= 2., "镜头记录或介质折射率无效")
    heights = [v["camera"][1] for v in views]
    band = [i for i, h in enumerate(heights) if abs(h) <= .5]
    require(band and band[-1]-band[0]+1 <= fps*.5 and
            all(heights[i] < heights[i-1] for i in band if i), "相机在平均水线附近停留过久或回升")
    deep = next((i for i, h in enumerate(heights) if h <= -2.), len(heights))
    require(band[-1] < deep < len(heights) and deep-band[0] <= fps*1.3,
            "穿过水线后未及时潜到两米")
    radius = math.asin(1./ior)
    arc = 0
    margin = math.radians(5.)
    for row in reversed(views):
        p, q = row["camera"], row["target"]
        vertical = (q[1]-p[1])/math.dist(p, q)
        tilt = math.acos(min(1., max(-1., vertical)))
        half = .5*row["viewFovRadians"]
        # 斜仰拍时，画面上边中心落在折射锥内，下边中心越过临界角。
        if not (margin < tilt < radius-margin and abs(half-tilt) < radius-margin and tilt+half > radius+margin):
            break
        arc += 1
    require(arc >= fps*1.5, "片尾未持续斜仰拍斯涅尔窗")
    return dict(meanLevelBand=[band[0], band[-1]], firstTwoMetres=deep,
                criticalAngleDegrees=math.degrees(radius), obliqueFrames=arc)


def check_window(diagnostic, beauty):
    """在同帧诊断图中分离透射与全反射，比较成片原图的中位亮度。"""
    require(diagnostic.shape == beauty.shape, "折射诊断与原图尺寸不符")
    difference = diagnostic[:, :, 1].astype(np.int16) - diagnostic[:, :, 0]
    through, mirror = difference > 70, difference < -70
    borders = [float(edge.mean()) for edge in (through[0], through[-1], through[:, 0], through[:, -1])]
    full = max(borders) < .03
    if full:
        require(.14 < through.mean() < .45 and mirror.mean() > .5, "完整折射窗口缺失")
    else:
        require(.2 < through.mean() < .75 and mirror.mean() > .2 and .08 < borders[0] < .95
                and max(borders[1:]) < .45, "斜仰拍的窗沿或周围反射缺失")
        # 平滑圆弧在同一行至多穿过两次。只统计相邻的透射和全反射像素。
        changes = (through[:, 1:] & mirror[:, :-1]) | (mirror[:, 1:] & through[:, :-1])
        require(np.count_nonzero(changes, axis=1).mean() > 2., "窗沿缺少短浪形成的交错反射")
    _, _, stats, _ = cv2.connectedComponentsWithStats(through.astype(np.uint8), connectivity=8)
    main = float(stats[1:, cv2.CC_STAT_AREA].max()/through.sum())
    require(main > (.95 if full else .6), "短浪打散了折射窗口")
    luma = .2126*beauty[:, :, 0] + .7152*beauty[:, :, 1] + .0722*beauty[:, :, 2]
    sky, water = float(np.median(luma[through])), float(np.median(luma[mirror]))
    require(sky-water > (30. if full else 0.), "透射天空与全反射区缺少明暗层次")
    return dict(transmission=float(through.mean()), reflection=float(mirror.mean()), connectedFraction=main,
                transmissionAtBorders=borders, skyLuma=sky, reflectionLuma=water, lumaDifference=sky-water)


def check_sky_residual(diagnostic, beauty, empty):
    """剔除前景和折射边界，在透射窗内部查找错位的链环轮廓。"""
    require(diagnostic.shape == beauty.shape == empty.shape, "隐藏链环对照的画幅不符")
    delta = np.max(np.abs(beauty.astype(np.int16) - empty), axis=2)
    through = (diagnostic[:, :, 1].astype(np.int16) - diagnostic[:, :, 0] > 70) & (diagnostic[:, :, 2] < 48)
    interior = cv2.erode(through.astype(np.uint8), np.ones((25, 25), np.uint8)).astype(bool)
    changed = delta > 24
    foreground = int(np.count_nonzero(changed & (np.max(diagnostic, axis=2) < 32)))
    require(foreground > 100 and interior.mean() > .08, "缺少真实前景差异或窗内可比较区域")
    patches = (interior & changed).astype(np.uint8)
    _, _, stats, _ = cv2.connectedComponentsWithStats(patches, connectivity=8)
    largest = int(stats[1:, cv2.CC_STAT_AREA].max(initial=0))
    ratio = float(patches.sum()/interior.sum())
    require(largest < 45 and ratio < .0002, "透射窗内出现错位的链环投影")
    return dict(foregroundPixels=foreground, skyPixels=int(interior.sum()), changedFraction=ratio,
                largestPatch=largest)


def hidden_links(folder, proof, report, project):
    from capture_variants import change

    info = read(folder/"inputs.json")
    require(not info["coaxial"] and info["width"] == 1920 and {1390, 1474}.issubset(info["frames"])
            and all(proof["inputs"][k] == info[k] for k in ("source", "shaders", "player")),
            "隐藏链环对照的工程、着色器、Player 或画幅不符")
    views = report["routeFrames"]
    require(read(folder/"runtime.json")["routeFrames"][:len(views)] == views, "隐藏链环对照的航线或动画不同")
    variant = folder/"project"
    asset = "assets/underwater.azurelevel"
    expected = read(project/asset)
    change(expected, "no-links")
    inputs = project_inputs(variant)
    require(inputs == info["project"] and read(variant/asset) == expected and
            inputs == {**proof["inputs"]["project"], asset: inputs[asset]}, "对照应仅隐藏链环网格")
    return read(folder/"checksums.json")


def dry_hull(boundary, marker):
    """逐像素判定是否穿水。浮标标记向内收缩一圈，避开自发光边缘。"""
    require(marker.shape == boundary.shape and boundary.ndim == 3 and boundary.shape[2] == 3,
            "穿水分类和材质标记尺寸不符")
    # 诊断 2 将水上未穿水的视线编码为中性灰。水上、水下的界面均为彩色。
    neutral = (np.ptp(boundary, axis=2) <= 2) & (boundary[:, :, 0] >= 12) & (boundary[:, :, 0] <= 32)
    pink = np.minimum(marker[:, :, 0], marker[:, :, 2]).astype(np.int16)
    signal = (pink >= 130) & (pink - marker[:, :, 1] > 65)
    interior = cv2.erode(signal.astype(np.uint8), np.ones((3, 3), np.uint8)).astype(bool)
    return neutral & interior


def seam_size(rgb, hull=None):
    """日间穿水画面里，明亮像素之间近黑细缝的最大跨度。"""
    # 宽暗面由上下两侧的亮度判别。护圈凹槽另核对实拍的界面和材质标记。
    stride = max(3, round(rgb.shape[0] / 70))
    peak = np.max(rgb[:, :, :3], axis=2)
    line = (peak[stride:-stride] <= 11) & (peak[:-2*stride] >= 40) & (peak[2*stride:] >= 40)
    if hull is not None:
        require(hull.shape == peak.shape and hull.dtype == np.bool_, "浮标标记与实拍画幅不符")
        line &= ~hull[stride:-stride]
    if not line.any():
        return 0
    _, _, stats, _ = cv2.connectedComponentsWithStats(line.astype(np.uint8), connectivity=8)
    return int(stats[1:, cv2.CC_STAT_WIDTH].max(initial=0))


def check_seam(rgb, key, hull=None):
    span = seam_size(rgb, hull)
    require(span < max(12, rgb.shape[1] // 100), f"第 {key} 帧穿水时出现连续近黑边缘，跨度 {span} 像素")
    return span


def scan(frame, previous):
    thumb = cv2.resize(frame,(240,135),interpolation=cv2.INTER_AREA)
    luma = cv2.cvtColor(thumb,cv2.COLOR_RGB2GRAY)
    mean = float(luma.mean())
    require(8.<mean<245., "发现黑帧或白帧")
    clipped = float((luma>=250).mean())
    change = float(cv2.absdiff(previous,thumb).mean()) if previous is not None else 0.
    require(clipped<.15 and change<50., "相邻画面突变或出现大面积过曝")
    return thumb, [mean,clipped,change]


def decode(movie, source, count, originals, *, warmup=DIVE.warmup, waterline=WATERLINE, controls=None):
    with tempfile.TemporaryDirectory(dir=source) as temporary:
        folder = Path(temporary)
        checks = folder / "frames.txt"
        # Two sinks consume the same decode. SHA-256 covers the unscaled YUV
        # pictures. Explicit BT.709 conversion keeps RGB comparisons meaningful.
        command = [ffmpeg(), "-nostdin","-v","info","-xerror","-copyts","-i",str(movie),
                   "-map","0:v:0","-an","-fps_mode","passthrough","-enc_time_base","demux",
                   "-pix_fmt","yuv420p","-f","framehash","-hash","sha256",str(checks),
                   "-map","0:v:0","-an","-fps_mode","passthrough","-vf",
                   "scale=in_color_matrix=bt709:in_range=tv:out_range=pc,format=rgb24",
                   "-f","rawvideo","pipe:1"]
        previous, rows, errors = None, [], {}
        edges, native_edges, raw_spans = {}, {}, {}
        logs = folder/"decode.log"
        with logs.open("wb") as output, subprocess.Popen(command,stdout=subprocess.PIPE,stderr=output) as player:
            try:
                for i in range(count):
                    raw = player.stdout.read(1920*1080*3)
                    require(len(raw)==1920*1080*3, f"第 {i} 帧解码中断")
                    frame = np.frombuffer(raw,dtype=np.uint8).reshape(1080,1920,3)
                    previous, row = scan(frame,previous)
                    rows.append(row)
                    key = i+warmup
                    if key in waterline:
                        hull = None
                        if controls is not None:
                            pair = controls[key]
                            with Image.open(pair["boundary"]) as air, Image.open(pair["buoy"]) as marker:
                                hull = dry_hull(np.asarray(air.convert("RGB")), np.asarray(marker.convert("RGB")))
                            raw_spans[key] = dict(decoded=seam_size(frame), dryBuoyPixels=int(hull.sum()))
                        edges[key] = check_seam(frame, key, hull)
                    if key in originals:
                        with Image.open(source/"frames"/f"frame_{key:06d}.png") as image:
                            original = np.asarray(image.convert("RGB"))
                        if key in waterline:
                            if controls is not None:
                                raw_spans[key]["native"] = seam_size(original)
                            native_edges[key] = check_seam(original, key, hull)
                        delta = cv2.absdiff(frame,original)
                        errors[i] = float(delta.mean())
                        require(errors[i]<7., f"正片第 {i} 帧与原生输入不符")
                require(not player.stdout.read(1) and player.wait(timeout=12)==0,"存在额外画面或解码错误")
            finally:
                if player.poll() is None:
                    player.terminate()
        media = logs.read_text(encoding="utf8",errors="replace").split("Stream mapping:")[0]
        require("Video: h264" in media and "yuv420p(tv, bt709" in media and "Audio:" not in media
                and "1920x1080" in media and "60 fps" in media, "H.264 流、尺寸或颜色标记不符")
        result = verify_times(checks.read_text(encoding="utf8"), count)
        require(set(errors)=={i-warmup for i in originals if i>=warmup}, "漏检原图")
        samples = np.array(rows)
        return dict(result, lumaRange=[float(samples[:,0].min()),float(samples[:,0].max())],
                    maxWhite=float(samples[:,1].max()), peakChange=float(samples[:,2].max()),
                    peakIndex=int(samples[:,2].argmax()), meanErrors=errors, samples=rows,
                    seamPixels=edges, nativeSeamPixels=native_edges, rawSeamSpans=raw_spans)


def inspect(folder, baseline=None, interface=None, no_links=None, waterline=None):
    source = folder / DIVE.name
    movie = folder / "underwater.mp4"
    proof = read(folder / "underwater.json")
    require((proof["frames"],proof["warmup"],proof["fps"])==(1440,36,60), "成片参数错误")
    require(digest(movie)==proof["sha256"] and digest(source / "runtime.json")==proof["runtime"]
            and digest(source/"frames/capture_manifest.json")==proof["manifest"]
            and digest(source/"png-sha256.json")==proof["pictures"],"实拍文件发生变化")
    require(read(source/"inputs.json")==proof["inputs"], "工程快照变化")
    project = source/"project"
    require(project_inputs(project)==proof["inputs"]["project"] and
            read(project/"project.azureproject")["startupScene"]==LEVEL, "关卡或模型有变化")
    manifest = read(source/"frames/capture_manifest.json")
    check_capture(DIVE,manifest)
    require(manifest["qaLight"]=="scene" and manifest["objectShadowPages"]==1, "影片缺少场景灯光或投影")
    report = read(source/"runtime.json")
    require(trajectory(report,DIVE)==proof["trajectory"], "相机轨迹变化")
    level = read(project/"assets/underwater.azurelevel")
    sea = next(n for n in level["nodes"] if n["id"] == "ocean")["components"]
    ior = sea["azure.water-medium"]["data"]["refractiveIndex"]
    framing = check_framing(report["routeFrames"][DIVE.warmup:], ior, DIVE.fps)
    framing["peakCameraAcceleration"] = camera_acceleration(report["routeFrames"][DIVE.warmup:], DIVE.fps)
    hashes = read(source/"png-sha256.json")
    require(len(hashes)==DIVE.frames+DIVE.warmup and len(set(hashes[DIVE.warmup:]))==DIVE.frames
            and all(re.fullmatch("[a-f0-9]{64}",v) for v in hashes), "原图序列不完整或重复")
    require(proof["keys"]==[f"frame_{i:06d}.png" for i in KEYS], "关键帧目录不完整")
    for i in KEYS:
        path = source / "frames" / f"frame_{i:06d}.png"
        require(digest(path)==hashes[i],f"原生关键帧发生变化 {i}")
    if baseline:
        control = read(baseline / "inputs.json")
        references = read(baseline / "checksums.json")
        require(not control["coaxial"] and control["width"]==1920 and len(control["frames"])>0
                and control["frames"]==sorted(set(control["frames"])), "独立对照需要原生航线和递增的帧号")
        require(all(proof["inputs"][k]==control[k] for k in ("source","shaders","player")), "对照的关卡、着色器或 Player 不同")
        require(read(baseline/"runtime.json")["routeFrames"][:1476]==report["routeFrames"], "对照的相机路线不同")
        for i in control["frames"]:
            require(i in KEYS, "缺少对照帧")
            path = baseline/"captures"/f"view-{i:04d}.png"
            require(digest(path)==references[path.name], "独立对照图已修改")
            with Image.open(path) as a, \
                    Image.open(source/"frames"/f"frame_{i:06d}.png") as b:
                require(np.array_equal(np.asarray(a),np.asarray(b)), f"第 {i} 帧与独立采集有差异")
    require(not no_links or interface, "隐藏链环的对照还需要折射诊断")
    if interface:
        info = read(interface/"inputs.json")
        require(not info["coaxial"] and info["width"] == 1920 and 1474 in info["frames"]
                and all(proof["inputs"][k] == info[k] for k in ("source", "shaders", "player")),
                "折射诊断的工程、着色器、Player 或画幅不符")
        views = read(interface/"runtime.json")["routeFrames"]
        checksums = read(interface/"checksums.json")
        if no_links:
            require(1390 in info["frames"], "链环对照需要两个仰拍时刻的折射诊断")
            blank = hidden_links(no_links, proof, report, project)
        windows = {}
        for index in (1390, 1474):
            if index not in info["frames"]:
                continue
            require(views[index] == report["routeFrames"][index], "折射诊断的机位不符")
            image = interface/"captures"/f"view-{index:04d}.png"
            require(digest(image) == checksums[image.name], "折射诊断已修改")
            with Image.open(image) as mask, Image.open(source/"frames"/f"frame_{index:06d}.png") as frame:
                diagnostic, beauty = np.asarray(mask.convert("RGB")), np.asarray(frame.convert("RGB"))
                windows[index] = check_window(diagnostic, beauty)
                if no_links:
                    path = no_links/"captures"/image.name
                    require(digest(path) == blank[path.name], "隐藏链环对照已修改")
                    with Image.open(path) as empty:
                        windows[index]["skyResidual"] = check_sky_residual(
                            diagnostic, beauty, np.asarray(empty.convert("RGB")))
        framing["windows"] = windows
    controls = waterline_controls(waterline, proof, report, project) if waterline else None
    result = decode(movie,source,DIVE.frames,KEYS,controls=controls)
    return dict(result,source=proof["sha256"],nativeFrames=len(KEYS), framing=framing,
                comparedFrames=control["frames"] if baseline else [])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folder",type=Path)
    parser.add_argument("--baseline",type=Path,help="同机位正常投影的原生对照目录")
    parser.add_argument("--interface",type=Path,help="同机位折射与全反射诊断图目录")
    parser.add_argument("--no-links",type=Path,help="同机位仅隐藏链环网格的原生对照目录")
    parser.add_argument("--waterline",type=Path,help="穿水段的界面分类与浮标自发光对照目录")
    args = parser.parse_args()
    result = inspect(args.folder.resolve(),args.baseline,args.interface,args.no_links,args.waterline)
    write(args.folder/"verification.json",result)
    print(json.dumps({key:value for key,value in result.items() if key!="samples"},indent=2))
