"""将两次实拍按同一时间码或同一个独立机位并排输出。"""
import argparse
import os
from pathlib import Path
import re
import subprocess

from check_film import verify_times
from observatory_film import DIVE, digest, ffmpeg, read, require, reserve, write
from observatory_views import DIVE_CHAPTERS, WATER_VIEWS, sequence


def check_pair(log, count):
    require("#dimensions 0: 1920x656" in log.splitlines(), "对照片解码尺寸不符")
    return verify_times(log, count, frame_size=(1920, 656))


def check_container(log, count):
    """解码器会补齐末帧时长，另查输入容器的总时长和平均帧率。"""
    media = log.split("Stream mapping:", 1)[0]
    timer = re.search(r"Duration: (\d+):(\d+):(\d+)\.(\d\d),", media)
    require(timer, "缺少对照片的容器时长")
    hour, minute, second, fraction = map(int, timer.groups())
    ticks = ((hour * 60 + minute) * 60 + second) * 100 + fraction
    require(ticks * DIVE.fps == count * 100 and re.search(r"\b60 fps\b", media),
            "对照片末帧时长或容器帧率不符")
    require("Video: h264" in media and "1920x656" in media and "yuv420p(tv, bt709" in media
            and "Audio:" not in media, "对照片的编码、画幅或颜色标记不符")


def source_movies(run, previous, movie, view):
    prior = read(previous / "Observatory.json")
    if view is None:
        old = previous / "underwater.mp4"
        new = movie / old.name
        require(digest(old) == prior["sha256"][old.name] and
                (prior["width"], prior["height"], prior["fps"], prior["frames"], prior["warmup"]) ==
                (1920, 1080, DIVE.fps, DIVE.frames, DIVE.warmup), "参照影片或时基已变")
        require(digest(new) == read(movie / "underwater.json")["sha256"] ==
                read(movie / "verification.json")["source"], "复拍影片或验片记录已变")
        return old, new

    shot, _ = sequence(view)
    roots = [run / base / (view.name + "-motion") for base in ("previous-closeups", "closeups")]
    clips = [root / (view.name + ".mp4") for root in roots]
    old, new = [read(root / "inputs.json") for root in roots]
    require(old["source"] == prior["sourceProject"] and
            all(old[k] == new[k] for k in ("player", "shaders", "libraries")), "固定机位的来源或运行时不符")
    for folder, clip in zip(roots, clips):
        record = read(folder / "verification.json")
        report = folder / "runtime.json"
        require(record["sha256"] == digest(clip) and record["shot"] == shot.record()
                and record["frames"] == shot.frames and record["runtime"] == digest(report), "近景影片或时钟已变")
        view.verify(read(report), count=shot.frames + shot.warmup)
    return tuple(clips)


def layout(font, view, duration):
    require(font.is_file() and "'" not in font.as_posix(), "需要可读取的中文字体文件")
    face = font.resolve().as_posix().replace(":", r"\:")

    def label(value, x, y, size, color="0xEBF5FF"):
        return f"drawtext=fontfile='{face}':text='{value}':fontsize={size}:fontcolor={color}:x={x}:y={y}"

    def box(x, y, width, height, color):
        return f"drawbox={x}:{y}:{width}:{height}:color={color}:t=fill"

    filters = [
        "pad=1920:656:0:58:0x09182C", box(958, 58, 4, 540, "0x09182C"),
        box(24, 16, 5, 26, "0x72A1CF"), box(984, 16, 5, 26, "0xFF925C"),
        label("原版", 43, 15, 26), label("复拍版", 1003, 15, 26),
        label(view.title if view else "浮标下的观测站", 24, 612, 22, "0xC4D7EC"),
        label("同一机位" if view else "同一时间码", 984, 612, 22, "0x93ADC8")]
    if view:
        filters.append(label("每秒 60 帧 · 连续六秒", 1112, 612, 22))
    else:
        ends = [start for start, _ in DIVE_CHAPTERS[1:]] + [DIVE.frames]
        for (start, title), end in zip(DIVE_CHAPTERS, ends):
            filters.append(label(title, 1112, 612, 22) + f":enable='between(n,{start},{end-1})'")
    filters.append(box(0, 652, 1920, 4, "0x365777"))
    half = ("scale=960:540:flags=lanczos:in_color_matrix=bt709:out_color_matrix=bt709:"
            "in_range=tv:out_range=tv,setsar=1,setpts=PTS-STARTPTS")
    bar = f"color=c=0xff995e:s=1920x4:r=60:d={duration}[bar]"
    return (f"[0:v]{half}[old];[1:v]{half}[new];[old][new]hstack=inputs=2:shortest=1," +
            ",".join(filters) + f"[pair];{bar};[pair][bar]overlay=x='-1920+1920*(n/{duration*60})':"
            "y=652:shortest=1[out]")


def compose(run, previous, movie, font, view=None):
    stem = "paired-" + view.name if view else "paired"
    target = run / (stem + ".mp4")
    proof = target.with_suffix(".json")
    require(not target.exists() and not proof.exists(), "对照输出已存在")
    reserve(run, 175)
    count = sequence(view)[0].frames if view else DIVE.frames
    clips = source_movies(run, previous, movie, view)
    hashes = [digest(p) for p in clips]
    binary = ffmpeg()
    cmd = [binary, "-nostdin", "-n", "-v", "warning", "-filter_complex_threads", "3"]
    for clip in clips:
        cmd.extend(["-threads", "3", "-i", str(clip)])
    # 多路叠加可能沿用容器时间基。显式给出每帧时长，避免末帧时长为零。
    cmd.extend(["-filter_complex", layout(font, view, count//DIVE.fps), "-map", "[out]", "-an",
                "-r", str(DIVE.fps), "-fps_mode", "cfr",
                "-c:v", "libx264", "-threads", "6", "-preset", "veryfast", "-crf", "16", "-g", "120",
                "-pix_fmt", "yuv420p", "-movflags", "+faststart", "-color_range", "tv", "-colorspace", "bt709",
                "-color_primaries", "bt709", "-color_trc", "bt709", str(target)])
    subprocess.run(cmd, check=True)
    decoded = subprocess.run([binary, "-nostdin", "-xerror", "-v", "info", "-nostats", "-threads", "3",
                              "-i", str(target), "-fps_mode", "passthrough", "-enc_time_base", "demux",
                              "-pix_fmt", "yuv420p", "-f", "framehash", "-hash", "sha256", "-"],
                             check=True, capture_output=True, encoding="utf8", errors="replace")
    check_container(decoded.stderr, count)
    checked = check_pair(decoded.stdout, count)
    require(hashes == [digest(p) for p in clips], "录制期间来源变化")
    write(proof, dict(checked, inputs=hashes, command=cmd, rate=DIVE.fps, width=1920, height=656,
                      sha256=digest(target)))
    print(target, count, checked["decoded"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=Path)
    parser.add_argument("--previous", type=Path, required=True, help="上一轮验片目录")
    parser.add_argument("--movie", type=Path, help="本次主片目录，默认读取任务内的 film")
    parser.add_argument("--view", choices=[v.name for v in WATER_VIEWS], help="指定机位时配对六秒近景")
    parser.add_argument("--font", type=Path, default=Path(os.environ.get("WINDIR", "C:/Windows")) / "Fonts/msyhbd.ttc")
    args = parser.parse_args()
    selected = next((v for v in WATER_VIEWS if v.name == args.view), None)
    compose(args.run.resolve(), args.previous, args.movie or args.run / "film", args.font, selected)
