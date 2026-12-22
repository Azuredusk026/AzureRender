"""Local checks for the fixed coast and sunset cameras in the five-shot edit."""

import argparse
from itertools import combinations
import json
from pathlib import Path

import cv2
import numpy as np

from check_sky_edit import FRAMES, timeline


def frames(video, shot, start, stop, *, clip=False):
    first, last = next((i, j) for name, i, j in timeline("five") if name == shot)
    count = last - first + 1 if clip else FRAMES
    if clip:
        first = 0
    capture = cv2.VideoCapture(str(video))
    try:
        if (not capture.isOpened() or capture.get(cv2.CAP_PROP_FRAME_COUNT) != count
                or abs(capture.get(cv2.CAP_PROP_FPS) - 30.) > .01
                or not capture.set(cv2.CAP_PROP_POS_FRAMES, first + start)):
            raise ValueError(f"Expected {count} seekable frames at 1080p30")
        for i in range(start, stop):
            ok, image = capture.read()
            if not ok or image.shape != (1080, 1920, 3):
                raise ValueError(f"Invalid frame {first + i}")
            yield i, image
    finally:
        capture.release()


def shore(video, *, clip=False):
    return shore_flow(frames(video, "coast", 24, 352, clip=clip))


def motion_summary(rows, outer):
    """Compare simultaneous directions before averaging across the shot."""
    count, positive, speed, dx, dy = np.asarray(rows).T
    ox, oy = np.asarray(outer).T[-2:]
    valid = (np.hypot(dx, dy) > 1e-6) & (np.hypot(ox, oy) > 1e-6)
    cross = ox * dy - oy * dx
    dot = ox * dx + oy * dy
    angles = np.degrees(np.arctan2(np.abs(cross[valid]), dot[valid]))
    moving = speed[count > 0]
    result = dict(pairs=len(rows), movingPairs=len(moving), comparedPairs=len(angles),
                  over45=int((angles > 45.).sum()), over90=int((angles > 90.).sum()))
    if len(moving):
        result.update(landward=float(positive.sum() / count.sum()),
                      positivePairs=int((moving > 0).sum()), median=float(np.median(moving)),
                      bearing=float(np.degrees(np.arctan2(dy.sum(), dx.sum()))),
                      coherence=float(np.hypot(dx.sum(), dy.sum()) / count.sum()))
    return result


def shore_flow(images):
    # Fixed beach normal, projected onto this camera's sensor (Y down).
    # The first two patches can both be offshore at low water. Track
    # the inlet too, and report the intermittently dry swash separately.
    samples = {"outer": [], "inner": [], "inlet": [], "wash": []}
    previous = None
    for i, image in images:
        if i % 3:
            continue
        gray = cv2.cvtColor(image[300:920, :980], cv2.COLOR_BGR2GRAY)
        if previous is not None:
            flow = cv2.calcOpticalFlowFarneback(previous, gray, None, .5, 4, 25, 4, 7, 1.5, 0)
            for name, f in (("outer", flow[24:122:3, 70:550:3]),
                            ("inner", flow[152:288:3, 50:585:3]),
                            ("inlet", flow[290:387:3, 604:855:3]),
                            ("wash", flow[450:596:3, 710:892:3])):
                speed = np.linalg.norm(f, axis=2)
                normal = f[..., 0] * .40 + f[..., 1] * .9165
                mask = (speed > .38) & (speed < 34.)
                moving = normal[mask]
                if not len(moving):
                    if name == "wash":
                        samples[name].append((0, 0, 0., 0., 0.))
                        continue
                    raise ValueError(f"No moving texture in {name} at {i}")
                # Give one vote to each moving pixel. Near-field texture
                # otherwise dominates the mean because it travels farther.
                direction = (f[mask] / speed[mask, None]).sum(axis=0, dtype=np.float64)
                samples[name].append((len(moving), (moving > 0).sum(), np.median(moving), *direction))
        previous = gray
    result = {}
    for name, rows in samples.items():
        if len(rows) != 109:
            raise ValueError(f"Incomplete coast motion sample for {name}")
        result[name] = motion_summary(rows, samples["outer"])
    return result


def turn_degrees(waves):
    wet = [zone for name, zone in waves.items() if name != "wash"]
    return max(abs((a["bearing"] - b["bearing"] + 180.) % 360. - 180.)
               for a, b in combinations(wet, 2))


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


def failures(waves, sky=None):
    for name, zone in waves.items():
        if name == "wash":
            continue  # Backwash and exposed sand are expected here.
        if zone["landward"] <= .5 or zone["median"] <= 0:
            yield f"Reverse motion in {name}"
    # This is an image-space check for the fixed fourth camera only.
    if turn_degrees(waves) > 45.:
        yield "Disjoint coast motion"
    if sky is None:
        return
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
    parser.add_argument("--coast-clip", action="store_true", help="检查 378 帧的潮汐岬源片")
    args = parser.parse_args()
    cv2.setNumThreads(2)
    coast = shore(args.video, clip=args.coast_clip)
    dusk = None if args.coast_clip else sunset(args.video)
    issues = list(failures(coast, dusk))
    print(json.dumps(dict(coast=coast, turnDegrees=turn_degrees(coast), dusk=dusk, issues=issues),
                     indent=2, allow_nan=False))
    raise SystemExit(int(bool(issues)))
