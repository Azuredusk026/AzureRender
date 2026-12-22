"""制作潮汐岬同时间对照和本机海天点评页。"""
import argparse
from contextlib import contextmanager
from dataclasses import replace
import json
from pathlib import Path
import subprocess

import cv2
from PIL import Image, ImageDraw, ImageFont

import ocean_showcase as film


FIXED = replace(next(s for s in film.SHOTS if s.name == "coast"), first=0)
CROP = (80, 352, 960, 540)
TITLES = {
    "dawn": "晨浪", "beams": "云隙光", "buoy": "浮标起伏", "coast": "潮汐岬",
    "sunset": "日落至暮光", "wide": "岬角全景", "rock": "礁石近景",
    "foam": "浅滩碎石", "tide": "低机位浪涌", "comparison": "同机位对照",
}
MOVIES = (
    ("ocean-sky", "海天五镜", film.SHOTS),
    ("fft-sky", "FFT 海面与天空", film.OFFSHORE),
    ("ocean-coast", "近岸浅水", film.TOUR),
    ("coast-compare", "前后对照", (replace(FIXED, name="comparison"),)),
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


def chapters(shots):
    # Navigation jumps to the centre of a dissolve, or exactly to a cut.
    return [dict(name=TITLES[shot.name], key=shot.name,
                 start=shot.first + (film.DISSOLVE // 2 if shot.first and not shot.end_pose else 0),
                 preview=shot.first + round(shot.frames * (.21 if shot.name == "sunset" else .49)))
            for shot in shots]


def make_page(run):
    film.reserve(run, 40)
    folder = run / "showcase"
    stills = folder / "stills"
    stills.mkdir(exist_ok=True)
    entries = []
    for stem, title, shots in MOVIES:
        movie = folder / (stem + ".mp4")
        if stem == "coast-compare" and not movie.is_file():
            continue
        meta = json.loads(movie.with_suffix(".json").read_bytes())
        fps = shots[0].fps
        count = shots[-1].first + shots[-1].frames
        if meta["frames"] != count or meta["fps"] != fps or film.digest(movie) != meta["sha256"]:
            raise ValueError(f"影片与验片记录不匹配 {movie}")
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
    page = folder / "Ocean-review.html"
    page.write_text(template.replace(marker, json.dumps(entries, ensure_ascii=False)), encoding="utf8")
    print(page)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--run", required=True, type=Path)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--compare", type=Path, help="原机位、相同时间、已裁去预热帧的 378 帧基准片")
    action.add_argument("--page", action="store_true")
    parser.add_argument("--font", type=Path, default=Path("C:/Windows/Fonts/msyhbd.ttc"))
    args = parser.parse_args()
    cv2.setNumThreads(2)
    if args.compare:
        compare(args.run.resolve(strict=True), args.compare.resolve(strict=True), args.font)
    else:
        make_page(args.run.resolve(strict=True))
