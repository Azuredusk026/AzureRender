"""制作潮汐岬同时间对照和本机海天点评页。"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
from dataclasses import replace
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np
from PIL import Image, ImageDraw, ImageFont

import ocean_showcase as film


FIXED = replace(next(s for s in film.SHOTS if s.name == "coast"), first=0)
CROP = (80, 352, 960, 540)
TITLES = {
    "dawn": "晨浪", "beams": "云隙光", "buoy": "浮标起伏", "coast": "潮汐岬",
    "sunset": "日落至暮光", "wide": "岬角全景", "rock": "礁石近景",
    "foam": "浅滩碎石", "tide": "低机位浪涌", "comparison": "同机位对照", "reef": "礁石整轮浪",
}
MOVIES = (
    ("ocean-sky", "海天五镜", film.SHOTS),
    ("fft-sky", "FFT 海面与天空", film.OFFSHORE),
    ("ocean-coast", "近岸浅水", film.TOUR),
    ("coast-compare", "前后对照", (replace(FIXED, name="comparison"),)),
)
CYCLE_MOVIES = (
    ("reef", "低机位", (film.CYCLES[0],)),
    ("channels", "俯视", (film.CYCLES[1],)),
    ("reef-compare", "阻流对照", (replace(film.CYCLES[0], name="reef-compare"),)),
    ("coast-cycle", "近岸长片", film.COAST_CYCLE),
    ("ocean-sky", "海天五镜", film.SHOTS),
)


@contextmanager
def video(path, fps, total):
    cap = cv2.VideoCapture(str(path))
    try:
        size = tuple(int(cap.get(k)) for k in (cv2.CAP_PROP_FRAME_WIDTH, cv2.CAP_PROP_FRAME_HEIGHT))
        if (not cap.isOpened() or size != (1920, 1080) or abs(cap.get(cv2.CAP_PROP_FPS) - fps) > .001
                or int(cap.get(cv2.CAP_PROP_FRAME_COUNT)) != total):
            raise ValueError(f"影片规格或长度错误 {path}")
        yield cap
    finally:
        cap.release()


def frame_at(cap, frame):
    if not cap.set(cv2.CAP_PROP_POS_FRAMES, frame):
        raise ValueError(f"无法定位第 {frame} 帧")
    ok, image = cap.read()
    if not ok:
        raise ValueError(f"无法读取第 {frame} 帧")
    return image


def legend(path, font):
    canvas = Image.new("RGBA", (1920, 1080))
    draw = ImageDraw.Draw(canvas)
    ink = (8, 17, 31, 207)
    draw.rectangle((959, 0, 960, 1079), fill=ink)
    draw.rectangle((0, 539, 1919, 540), fill=ink)
    for column, title in enumerate(("修复前", "修复后")):
        x = 24 + 960 * column
        accent = ("#d1ddeb", "#ffbd74")[column]
        for y, label in ((22, title), (562, title + "   /   浅水局部  1∶1")):
            face = ImageFont.truetype(str(font), 23 if y == 22 else 20)
            box = draw.textbbox((x + 17, y + 21), label, font=face, anchor="lm")
            draw.rounded_rectangle((x, y, box[2] + 15, y + 44), radius=5, fill=ink)
            draw.rectangle((x, y + 5, x + 3, y + 39), fill=accent)
            draw.text((x + 17, y + 21), label, anchor="lm", font=face, fill="#ffffff")
    canvas.save(path)


def comparison_graph():
    x, y, width, height = CROP
    steps = []
    for i in range(2):
        steps.extend([f"[{i}:v]settb=1/{FIXED.fps},setpts=PTS-STARTPTS,format=yuv444p,split[a{i}][b{i}]",
                      f"[a{i}]scale={width}:{height}:flags=lanczos[top{i}]",
                      f"[b{i}]crop={width}:{height}:{x}:{y}[crop{i}]"])
    steps.extend(["[top0][top1]hstack[top]", "[crop0][crop1]hstack[detail]",
                  "[top][detail]vstack[split]", "[split][2:v]overlay=format=yuv444,format=yuv420p[out]"])
    return ";".join(steps)


def verify_pair(before, after, result):
    """Verify the original pixels in both lower panes, excluding their labels and dividers."""
    x, y, width, height = CROP
    checks = []
    spec = (FIXED.fps, FIXED.frames)
    with video(before, *spec) as left, video(after, *spec) as right, video(result, *spec) as output:
        previous = None
        for frame in range(FIXED.frames):
            images = [reader.read()[1] for reader in (left, right, output)]
            if any(img is None for img in images):
                raise ValueError(f"对照缺少第 {frame} 帧")
            image = images[-1]
            if previous is not None and cv2.norm(image, previous, cv2.NORM_INF) == 0:
                raise ValueError(f"对照片重复第 {frame} 帧")
            previous = image
            for col, source in enumerate(images[:2]):
                start = col * width
                actual = image[height + 78:-4, start + 4:start + width - 4]
                expected = source[y + 78:y + height - 4, x + 4:x + width - 4]
                error = float(cv2.absdiff(actual, expected).mean())
                if error > 4.:
                    raise ValueError(f"第 {frame} 帧第 {col + 1} 列与输入不符")
                checks.append(dict(frame=frame, column=col, meanError=error))
    return checks


def compare(run, before, font):
    film.reserve(run, 250)
    folder = run / "showcase"
    after = folder / FIXED.name / "clip.mp4"
    result = folder / "coast-compare.mp4"
    labels = folder / "coast-legend.png"
    for source in (before, after):
        with video(source, FIXED.fps, FIXED.frames):
            pass
    if result.exists():
        raise FileExistsError(result)
    legend(labels, font)
    subprocess.run([film.ffmpeg(), "-n", "-v", "error", "-xerror", "-i", str(before), "-i", str(after),
                    "-framerate", str(FIXED.fps), "-i", str(labels),
                    "-filter_complex_threads", "4", "-filter_complex", comparison_graph(),
                    "-map", "[out]", "-an", "-c:v", "libx264", "-threads", "6", "-preset", "fast",
                    "-crf", "15", "-movflags", "+faststart", "-fps_mode", "cfr",
                    "-r", str(FIXED.fps), "-video_track_timescale", "30000", str(result)],
                   check=True)
    report = film.verify_movie(result, (FIXED,))
    report.update(before=film.digest(before), after=film.digest(after), crop=CROP,
                  checks=verify_pair(before, after, result))
    result.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
    print(result)


def reef_header(font: Path):
    bar = Image.new("RGB", (1920, 80), "#111b2b")
    draw = ImageDraw.Draw(bar)
    regular = font.with_name("msyh.ttc") if font.name.lower() == "msyhbd.ttc" else font
    title = ImageFont.truetype(str(font), 28)
    detail = ImageFont.truetype(str(regular if regular.is_file() else font), 21)
    letter = ImageFont.truetype(str(font), 25)
    for i, (name, hint, color) in enumerate((
            ("关闭礁石阻流", "坡岸上的连续水膜", "#a0bad5"), ("开启礁石阻流", "迎浪破碎、两侧分流与回流", "#f9be72"))):
        x = i * 960
        draw.rounded_rectangle((x+30, 23, x+35, 57), radius=2, fill=color)
        draw.text((x+54, 38), name, font=title, fill="white", anchor="lm")
        draw.text((x+272, 39), hint, font=detail, fill="#b8c7d8", anchor="lm")
        draw.text((x+929, 38), "AB"[i], font=letter, fill=color, anchor="rm")
    return cv2.cvtColor(np.asarray(bar), cv2.COLOR_RGB2BGR)


def reef_sources(folder: Path):
    inputs = []
    for shot in (film.CONTROL, film.CYCLES[0]):
        root = folder / shot.name
        film.check_inputs(root)
        film.check_cycle_input(root / "project", enabled=shot != film.CONTROL)
        film.check_sequence(shot, root / "frames")
        film.check_capture(shot, json.loads((root / "frames/capture_manifest.json").read_bytes()))
        film.check_runtime(shot, json.loads((root / "runtime.json").read_bytes()))
        inputs.append(json.loads((root / "inputs.json").read_bytes()))
    before, after = inputs
    if (before["player"] != after["player"] or
            before["project"] | {film.COAST_LEVEL: after["project"][film.COAST_LEVEL]} != after["project"]):
        raise ValueError("阻流对照要求相同的播放器、工程和网格")
    return inputs


def compare_reef(folder: Path, result: Path, font: Path):
    before, after = reef_sources(folder)
    shot = film.CYCLES[0]
    paths = [folder / s.name / "frames" for s in (film.CONTROL, shot)]
    command = [film.ffmpeg(), "-n", "-v", "error", "-xerror", "-f", "rawvideo", "-pix_fmt", "bgr24",
               "-video_size", "1920x1080", "-framerate", str(shot.fps), "-i", "pipe:0",
               *film.encode_options(shot), str(result)]
    canvas = np.empty((1080, 1920, 3), dtype=np.uint8)
    canvas[:80] = reef_header(font)

    def crop(path):
        image = cv2.imread(str(path))
        if image is None or image.shape != canvas.shape:
            raise ValueError(f"礁石源帧尺寸错误 {path}")
        return image[40:1040, 480:1440].copy()

    # Keep a bounded batch of crops and preserve PNG order across workers.
    end = shot.warmup + shot.frames
    with ThreadPoolExecutor(4) as pool, subprocess.Popen(command, stdin=subprocess.PIPE) as writer:
        for first in range(shot.warmup, end, 8):
            batch = [p / f"frame_{i:06d}.png" for i in range(first, min(first+8, end)) for p in paths]
            images = pool.map(crop, batch)
            for left, right in zip(images, images, strict=True):
                canvas[80:, :960] = left
                canvas[80:, 960:] = right
                canvas[:, 959:961] = (50, 40, 26)
                writer.stdin.write(canvas)
    if writer.returncode:
        raise subprocess.CalledProcessError(writer.returncode, command)
    report = film.verify_movie(result, (replace(shot, name="reef-compare"),))
    report.update(inputsOff=before, inputsOn=after, crop=[480, 40, 960, 1000])
    result.with_suffix(".json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf8")
    print(result)


def chapters(shots):
    # Navigation jumps to the centre of a dissolve, or exactly to a cut.
    offset = film.DISSOLVE // 2 if shots in (film.SHOTS, film.OFFSHORE) else 0
    return [dict(name=TITLES[shot.name], key=shot.name,
                 start=shot.first + (offset if shot.first else 0),
                 preview=shot.first + round(shot.frames * (.21 if shot.name == "sunset" else .49)))
            for shot in shots]


def cycle_chapters(shot):
    # These are observations along one uninterrupted camera take.
    phases = (("来浪", 0., 2.35), ("触礁", 3.95, 4.35), ("绕石分流", 4.75, 5.50),
              ("退水", 6.25, 6.70), ("余沫消散", 7.50, 8.45))
    return [dict(name=name, key=f"{shot.name}-{i}", start=round(start * shot.fps),
                 preview=round(preview * shot.fps)) for i, (name, start, preview) in enumerate(phases)]


def make_page(run, *, cycles=False):
    film.reserve(run, 40)
    folder = run / "showcase"
    stills = folder / "stills"
    stills.mkdir(exist_ok=True)
    entries = []
    movies = CYCLE_MOVIES if cycles else MOVIES
    reference = None
    for stem, title, shots in movies:
        movie = folder / (stem + ".mp4")
        optional = stem not in ("reef", "channels") if cycles else stem == "coast-compare"
        if optional and not movie.is_file():
            continue
        fps = shots[0].fps
        count = shots[-1].first + shots[-1].frames
        if cycles:
            meta = film.checked_report(movie, shots)
        else:
            # Existing review archives predate per-shot frame rates.
            meta = json.loads(movie.with_suffix(".json").read_bytes())
            if meta["frames"] != count or meta["fps"] != fps or film.digest(movie) != meta["sha256"]:
                raise ValueError(f"影片与验片记录不匹配 {movie}")
        if cycles and len(shots) == 1:
            inputs = meta["inputsOn" if stem == "reef-compare" else "inputs"]
            if not inputs["player"] or not inputs["project"].get("assets/shore.gltf"):
                raise ValueError("缺少浅水镜头的播放器或模型摘要")
            if reference is not None and inputs != reference:
                raise ValueError("同步镜头使用了不同的播放器或工程")
            reference = inputs
            sequence = cycle_chapters(shots[0])
        else:
            sequence = chapters(shots)
        with video(movie, fps, count) as capture:
            for chapter in sequence:
                image = frame_at(capture, chapter["preview"])
                # The two offshore cuts share shots. Keep one still per camera.
                path = stills / (chapter["key"] + ".jpg")
                if stem == "fft-sky" and path.exists():
                    continue
                if not cv2.imwrite(str(path), image, [cv2.IMWRITE_JPEG_QUALITY, 93]):
                    raise OSError(path)
        entries.append(dict(id=stem, title=title, fps=fps, count=count, chapters=sequence))
    template = Path(__file__).with_suffix(".html").read_text(encoding="utf8")
    marker = "/*MOVIES*/[]"
    if template.count(marker) != 1:
        raise ValueError("找不到影片清单插入点")
    if cycles:
        template = template.replace("海天与潮汐岬", "礁石绕流与白沫消散").replace("分镜", "观察点")
    page = folder / ("Reef-review.html" if cycles else "Ocean-review.html")
    page.write_text(template.replace(marker, json.dumps(entries, ensure_ascii=False)), encoding="utf8")
    print(page)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", required=True, type=Path)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--compare", type=Path, help="原机位、相同时间、已裁去预热帧的 378 帧基准片")
    action.add_argument("--compare-reef", action="store_true", help="用低机位和关闭阻流的同机位源帧制作左右对照")
    action.add_argument("--page", action="store_true")
    action.add_argument("--cycles", action="store_true", help="按同一轮浪的两个机位生成逐帧点评页")
    parser.add_argument("--font", type=Path, default=Path("C:/Windows/Fonts/msyhbd.ttc"))
    args = parser.parse_args()
    cv2.setNumThreads(2)
    if args.compare:
        compare(args.run.resolve(strict=True), args.compare.resolve(strict=True), args.font)
    elif args.compare_reef:
        run = args.run.resolve(strict=True)
        film.reserve(run, 180)
        compare_reef(run / "showcase", run / "showcase/reef-compare.mp4", args.font)
    else:
        make_page(args.run.resolve(strict=True), cycles=args.cycles)
