"""Local checks for the fixed coast and sunset cameras in the five-shot edit."""

import argparse
import json
from pathlib import Path

import cv2
import numpy as np

from check_sky_edit import FRAMES, timeline


def frames(video, shot, start, stop):
    first = next(i for name, i, _ in timeline("five") if name == shot)
    capture = cv2.VideoCapture(str(video))
    try:
        if (not capture.isOpened() or capture.get(cv2.CAP_PROP_FRAME_COUNT) != FRAMES
                or abs(capture.get(cv2.CAP_PROP_FPS) - 30.) > .01
                or not capture.set(cv2.CAP_PROP_POS_FRAMES, first + start)):
            raise ValueError("Expected a seekable five-shot 1080p30 film")
        for i in range(start, stop):
            ok, image = capture.read()
            if not ok or image.shape != (1080, 1920, 3):
                raise ValueError(f"Invalid frame {first + i}")
            yield i, image
    finally:
        capture.release()


def shore(video):
    # Fixed beach normal, projected onto this camera's sensor (Y down).
    # Avoid the advancing and draining film at the wet/dry boundary.
    samples = {"outer": [], "inner": []}
    previous = None
    for i, image in frames(video, "coast", 24, 352):
        if i % 3:
            continue
        gray = cv2.cvtColor(image[300:660, :640], cv2.COLOR_BGR2GRAY)
        if previous is not None:
            flow = cv2.calcOpticalFlowFarneback(previous, gray, None, .5, 4, 25, 4, 7, 1.5, 0)
            for name, f in (("outer", flow[24:122:3, 70:550:3]),
                            ("inner", flow[152:288:3, 50:585:3])):
                speed = np.linalg.norm(f, axis=2)
                normal = f[..., 0] * .40 + f[..., 1] * .9165
                moving = normal[(speed > .38) & (speed < 34.)]
                if not len(moving):
                    raise ValueError(f"No moving texture in {name} at {i}")
                samples[name].append((len(moving), (moving > 0).sum(), np.median(moving)))
        previous = gray
    result = {}
    for name, rows in samples.items():
        count, positive, speed = np.asarray(rows).T
        result[name] = dict(pairs=len(rows), landward=float(positive.sum() / count.sum()),
                            positivePairs=int((speed > 0).sum()), median=float(np.median(speed)))
    return result


def sunset(video):
    core, halo, rows, contrast, colors = [], [], [], [], []
    for i, image in frames(video, "sunset", 18, 319):
        gray = cv2.cvtColor(image[:596], cv2.COLOR_BGR2GRAY)[::2, ::2].astype(np.float32)
        if i < 115:
            core.append(gray[260:296, 375:395].max())
            halo.append(gray[242:284, 341:360].mean())
        if 100 <= i < 302:
            rows.append(gray[:235].mean(axis=1))
            region = gray[8:129]
            contrast.append((region - cv2.GaussianBlur(region, (0, 0), 10)).std())
        if i in (70, 110, 160, 210, 260, 317):
            colors.append(dict(frame=i, rgb=[image[y:y + 30].mean((0, 1))[::-1].tolist()
                                             for y in (10, 220, 410, 545)]))
        if i == 317:
            sky = gray[:210]
            glow = sky - cv2.GaussianBlur(sky, (0, 0), 3)
            _, _, components, _ = cv2.connectedComponentsWithStats((glow > 14).astype(np.uint8))
            area = components[1:, cv2.CC_STAT_AREA]
    # Subtract the whole region's brightness change before looking for a moving stripe.
    slope = np.diff(rows, axis=0)
    return dict(corePeak=float(abs(np.diff(core)).max()), haloPeak=float(abs(np.diff(halo)).max()),
                rowPeak=float(abs(slope - slope.mean(axis=1, keepdims=True)).max()),
                cloudMin=float(min(contrast)), starCount=len(area), starMax=int(area.max(initial=0)),
                colors=colors)


def failures(waves, sky):
    for name, zone in waves.items():
        if zone["landward"] <= .5 or zone["median"] <= 0:
            yield f"Reverse motion in {name}"
    for key, limit in (("corePeak", 15.), ("haloPeak", 6.), ("rowPeak", 1.5)):
        if sky[key] > limit:
            yield f"Discontinuity in {key}"
    if not sky["starCount"] or sky["starMax"] > 10:
        yield "Missing or oversized stars"
    if not all(b > g > r for r, g, b in sky["colors"][-1]["rgb"][:3]):
        yield "Unexpected twilight cast"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("video", type=Path)
    args = parser.parse_args()
    cv2.setNumThreads(2)
    coast, dusk = shore(args.video), sunset(args.video)
    issues = list(failures(coast, dusk))
    print(json.dumps(dict(coast=coast, dusk=dusk, issues=issues), indent=2, allow_nan=False))
    raise SystemExit(int(bool(issues)))
