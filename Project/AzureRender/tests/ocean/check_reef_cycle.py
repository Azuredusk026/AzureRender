"""核对固定机位整轮来浪、退水和白沫消散的时间范围。"""
from __future__ import annotations

import argparse
import json
from pathlib import Path

import cv2
import numpy as np


# Fixed 1080p camera crops around the exposed cluster, excluding open sea.
REGIONS = {"reef": (552, 380, 1380, 800), "channels": (600, 296, 1460, 904)}
FPS = 60
FRAMES = 9 * FPS
CUT_START = 23 * FPS


def measure(image: np.ndarray) -> tuple[int, int]:
    """White coverage and its brighter core, both in pixels."""
    blue, green, red = cv2.split(image)
    low = cv2.min(cv2.min(blue, green), red)
    spread = cv2.max(cv2.max(blue, green), red) - low
    return tuple(int(np.count_nonzero((low >= level) & (spread <= band)))
                 for level, band in ((195, 24), (210, 18)))


def assess(samples, area: int) -> dict:
    counts = np.asarray(samples)
    if counts.shape != (FRAMES, 2):
        raise ValueError("每个机位须包含连续 540 帧")
    if np.any(counts[:, 1] > counts[:, 0]) or np.any(counts < 0) or np.any(counts > area):
        raise ValueError("测区内的亮白像素计数无效")
    # Require a visible footprint for the full mask. The core tests contrast
    # against the same camera's background, including bright rock faces.
    if counts[:, 0].max() < .05 * area:
        raise ValueError("白沫没有明显覆盖石群周围的浅水")
    report = {}
    for name, series in zip(("white", "core"), counts.T):
        peak = int(series.argmax())
        top = int(series[peak])
        windows = series.reshape(-1, FPS // 2).mean(axis=1)
        if not 225 <= peak <= 408 or top <= 20 * max(1., windows[0]):
            raise ValueError(f"{name} 缺少清晰的入射浪峰")
        if not windows[12] > windows[13] > windows[14] > windows[15]:
            raise ValueError(f"{name} 退水段缺少连续消退过程")
        if max(windows[-2:]) >= .08 * top:
            raise ValueError(f"{name} 片尾仍有明显亮白覆盖")
        report[name] = dict(peakFrame=peak, peakPixels=top, halfSecondMeans=windows.tolist(),
                            decline=1. - float(windows[-1]) / top)
    return report


def check_format(cap, frames: int) -> None:
    if (not cap.isOpened() or abs(cap.get(cv2.CAP_PROP_FPS) - FPS) > .001
            or int(cap.get(cv2.CAP_PROP_FRAME_COUNT)) != frames):
        raise ValueError(f"需要 {frames} 帧的 60 fps 影片")


def inspect(movie: Path, angle: str, *, cut: Path | None = None) -> dict:
    cap = cv2.VideoCapture(str(movie))
    extended = None
    x0, y0, x1, y1 = REGIONS[angle]
    samples = []
    previous = None
    try:
        check_format(cap, FRAMES)
        if cut is not None:
            extended = cv2.VideoCapture(str(cut))
            check_format(extended, CUT_START + FRAMES)
            # Decode from the start, independent of the container's seek index.
            for i in range(CUT_START):
                if not extended.grab():
                    raise ValueError(f"近岸长片在第 {i} 帧中断")
        for i in range(FRAMES):
            ok, image = cap.read()
            if not ok or image.shape != (1080, 1920, 3):
                raise ValueError(f"第 {i} 帧无法按原生尺寸读取")
            if extended is not None:
                ok, frame = extended.read()
                if not ok or not np.array_equal(image, frame):
                    raise ValueError(f"近岸长片第 {CUT_START+i} 帧与低机位第 {i} 帧不同")
            # Natural retreat leaves lit sand in the lower right. Reject a
            # fade to black or a frozen last frame masquerading as decay.
            if cv2.mean(image[900:, 1620:])[1] < 80:
                raise ValueError(f"第 {i} 帧固定沙面过暗")
            small = cv2.resize(image, (240, 135), interpolation=cv2.INTER_AREA)
            if previous is not None and np.array_equal(previous, small):
                raise ValueError(f"第 {i} 帧与前一帧相同")
            previous = small
            samples.append(measure(image[y0:y1, x0:x1]))
        if cap.read()[0] or (extended is not None and extended.read()[0]):
            raise ValueError("成片末尾有多余画面")
    finally:
        cap.release()
        if extended is not None:
            extended.release()
    result = dict(camera=angle, region=REGIONS[angle], **assess(samples, (x1-x0)*(y1-y0)))
    if cut is not None:
        result["matchedTail"] = dict(first=CUT_START, frames=FRAMES)
    return result


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path, help="含 reef.mp4 和 channels.mp4 的目录")
    parser.add_argument("--cut", type=Path, help="逐帧核对近岸长片最后 9 秒与低机位原片")
    args = parser.parse_args()
    cv2.setNumThreads(2)
    print(json.dumps([inspect(args.directory / (k + ".mp4"), k, cut=args.cut if k == "reef" else None)
                      for k in REGIONS], indent=2))
