"""Audit local HDR bloom buffers and derive an asset-free scattering profile."""
from copy import deepcopy
from pathlib import Path

import cv2
import numpy as np

from . import atrium_lens_profile as lens
from .atrium_lighting_profile import digest, read, require


REPLAY = "5ba781a9b7708ec225f3ee87ee6173de734cdf0e20d44574ebc7d44b2529ced2"
DOWN = tuple(range(11205, 11278, 9))
UP = tuple(range(11286, 11350, 9))


def configuration(knee, forward, reverse, spread):
    require(knee.shape == (4,) and forward.shape == (4,) and reverse.shape == (4,)
            and spread.shape == (8, 4) and all(np.isfinite(x).all() for x in (knee, forward, reverse, spread)),
            "Invalid scattering controls")
    t = float(knee[0])
    r = .5 * t + 1e-5
    require(0 < t <= 16 and np.allclose(knee, [t, t - r, 2 * r, .25 / r], atol=2e-6, rtol=0)
            and np.allclose(forward[:3], 1., atol=2e-6, rtol=0)
            and tuple(reverse[1:]) == (0, 1, 0) and 0 < reverse[0] <= 1
            and np.all(spread[:, 1:] == 0) and np.all(spread[:, 0] == spread[0, 0])
            and 0 <= spread[0, 0] <= 1, "Unsupported knee, tint, energy split or octave weighting")
    return dict(levels=6, spread=float(spread[0, 0]), strength=float(reverse[0]), threshold=t)


def inspect(folder):
    folder = Path(folder)
    record = folder / "receipt.json"
    require(digest(record) == REPLAY, "Unrecognized local bloom replay")
    doc = read(record)
    require(doc["status"] == "passed" and doc["frame"] == 3534 and not doc["warnings"],
            "Incomplete bloom replay")
    events = doc["events"]

    def stage(event):
        return events[str(event)]["stages"][f"{event}-" + ("ps" if event == 11393 else "cs")]

    def verified(entry):
        path = folder / entry[0]
        require(path.name == entry[0] and path.stat().st_size == entry[1] and digest(path) == entry[2],
                "Changed bloom replay buffer")
        return path

    def block(event, slot):
        path = verified(stage(event)["buffers"][str(slot)])
        return np.fromfile(path, "<f4").reshape(-1, 4)

    current = "16349"
    levels = []
    for event in (11195,) + DOWN + UP:
        targets = events[str(event)]["targets"]
        require(len(targets) == 1, "Expected a single bloom target")
        target, data = next(iter(targets.items()))
        verified(data[-1])
        if event == 11195:
            require(current == target and data[-1][2] == lens.RESOURCES[16349][3],
                    "Bloom and display disagree on the HDR input")
            continue
        textures = stage(event)["resources"]
        require(textures["0"][0] == current, "Disconnected bloom pyramid")
        if event in DOWN:
            levels.append(target)
        else:
            require(textures["1"][0] == levels[-2 - UP.index(event)], "Unexpected bloom skip connection")
        current = target
    require(current == "15861" and data[-1][2] == lens.RESOURCES[15861][3]
            and stage(11393)["binary"] == lens.PROGRAM and stage(11393)["resources"]["1"][0] == current,
            "Changed bloom or display stage")
    transfer = block(11393, 1)
    knee = block(DOWN[0], 1)[1]
    require(np.array_equal(knee, transfer[10]) and block(DOWN[0], 0)[27, 0] == 1,
            "Bloom threshold or exposure mismatch")
    return configuration(knee, transfer[11], transfer[9], np.stack([block(event, 0)[0] for event in UP]))


def apply(scene, folder):
    params = inspect(folder)
    output = deepcopy(scene)
    settings = output["renderSettings"]
    require(settings.get("bloomEnabled") is True and settings.get("bloomStrength") == .095
            and settings.get("bloomThreshold") == 1.05 and "inputFilter" in settings.get("gradeLut", {}),
            "Expected a filtered, unmodified local display profile")
    settings.update(bloomStrength=params["strength"], bloomThreshold=params["threshold"])
    return output, {"render.bloomPyramidLevels": params["levels"], "render.bloomSpread": params["spread"],
                    "render.bloomScattering": True}


def highlight(values, threshold):
    c = np.maximum(values, 0)
    peak = c.max(axis=-1)
    r = threshold * .5 + 1e-5
    ramp = np.clip(peak - threshold + r, 0, 2 * r)
    excess = np.maximum(peak - threshold, .25 / r * ramp * ramp)
    return c * np.minimum(1., excess / np.maximum(peak, .0001))[..., None]


def extract(source, threshold, scatter):
    h, w = source.shape[:2]
    require(source.shape == (h, w, 3) and h > 0 and w > 0 and not (h % 2 or w % 2)
            and np.isfinite(source).all() and np.isfinite(threshold) and threshold >= 0,
            "Expected finite, even HDR input")
    if not scatter:
        return cv2.resize(np.maximum(0., source - threshold), (w // 2, h // 2))
    padded = cv2.copyMakeBorder(source, 2, 2, 2, 2, cv2.BORDER_REPLICATE)
    total = np.zeros((h // 2, w // 2, 3), np.float32)
    weights = np.zeros(total.shape[:2], np.float32)
    for j in range(5):
        for i in range(5):
            if (i + j) % 2:
                continue
            patch = padded[j:j + h, i:i + w]
            hot = highlight(cv2.resize(patch, (w // 2, h // 2)), threshold)
            weight = 4 if i % 2 else (2 if i == 2 else 1) * (2 if j == 2 else 1)
            factor = weight / (1 + hot[..., 0] * .212673 + hot[..., 1] * .715152 + hot[..., 2] * .072175)
            total += hot * factor[..., None]
            weights += factor
    return total / weights[..., None]


def pyramid(first, levels, spread, wide):
    require(isinstance(levels, int) and 1 <= levels <= 6 and 0 <= spread <= 1, "Invalid pyramid size or spread")
    h, w = first.shape[:2]
    align = 1 << (levels - 1)
    layers = [cv2.copyMakeBorder(first, 0, -h % align, 0, -w % align, cv2.BORDER_REPLICATE)]
    for _ in range(1, levels):
        previous = layers[-1]
        if wide:
            kernel = np.array([1, 8, 28, 56, 70, 56, 28, 8, 1], np.float32) / 256.
            extended = cv2.copyMakeBorder(previous, 8, 8, 8, 8, cv2.BORDER_REPLICATE)
            half = cv2.resize(extended, None, fx=.5, fy=.5)
            layers.append(cv2.sepFilter2D(half, -1, kernel, kernel)[4:-4, 4:-4])
        else:
            kernel = np.array([1, 3, 3, 1], np.float32) / 8.
            blurred = cv2.sepFilter2D(previous, -1, kernel, kernel, borderType=cv2.BORDER_REPLICATE)
            layers.append(blurred[1::2, 1::2])
    result = np.zeros_like(layers[0])
    fraction = int(spread * 255. + .5) / 255.
    for i, layer in enumerate(layers):
        scale = fraction ** i * (1 - fraction if i + 1 < levels else 1)
        result += scale * cv2.resize(layer, result.shape[1::-1])
    return result[:h, :w]


def audit(folder, lens_folder):
    params = inspect(folder)
    root = Path(lens_folder)
    cb = lens.inspect(root)
    profile = lens.coefficients(cb)
    values = np.fromfile(root / "input-15724.bin", "<f2").reshape(32, 32, 32, 4)
    table = values[..., :3].transpose(2, 0, 1, 3).astype(float)
    source = np.memmap(root / "input-16349.bin", "<f2", "r", shape=(1440, 2560, 4))[..., :3].astype(np.float32)
    display = np.memmap(root / "input-15929.bin", "u1", "r", shape=(1440, 2560, 4))
    real = lens.unpack(np.fromfile(root / "input-15861.bin", "<u4").reshape(720, 1280)).astype(np.float32)
    y, x = np.mgrid[5:1435:7, 4:2556:7].reshape(2, -1)
    xy = np.stack([x, y], axis=1)
    pixel = xy + .5
    radius2 = np.sum((pixel / [2560, 1440] - .5) ** 2, axis=1)
    delta = (pixel - [1280, 720]) * np.sqrt(radius2)[:, None]
    center = source[y, x].astype(float)
    for channel, gain in [(1, .004), (2, .006)]:
        center[:, channel] = lens.sample(source, xy - gain * delta)[:, channel]
    taps = np.stack([source[y + j, x + i] for i, j in [(1, 0), (-1, 0), (0, 1), (0, -1)]], 1)
    sharp = lens.detail(center, taps, profile["sharpness"])
    factor = 1. - radius2[:, None] * profile["radialFalloff"]
    result = {}
    threshold = params["threshold"]
    removed = highlight(sharp, threshold)

    def score(name, image, scatter):
        signal = lens.sample(image, pixel * .5 - .5)
        hdr = sharp + params["strength"] * (signal - (removed if scatter else 0.))
        error = abs(lens.grade(hdr * factor, table) - display[y, x, :3])
        result[name] = dict(linear=float(np.abs(image - real).mean()))
        for label, indices in [("all", x >= 0), ("left", x < 1280), ("right", x >= 1280),
                               ("bright", sharp.max(axis=1) > threshold)]:
            diff = error[indices]
            result[name][label] = dict(samples=len(diff), mae=float(diff.mean()), p99=float(np.percentile(diff, 99)))

    score("replay", real, True)
    for scatter, wide, label in [(False, False, "additive"), (True, False, "tent"), (True, True, "wide")]:
        base = extract(source, threshold, scatter)
        score(label, pyramid(base, params["levels"], params["spread"], wide), scatter)
    for mask in ("all", "left", "right", "bright"):
        require(result["wide"][mask]["mae"] < result["tent"][mask]["mae"]
                and result["wide"][mask]["mae"] < .55, "Unconfirmed scatter reconstruction")
    return dict(replay=REPLAY, frame=3534, down=list(DOWN), up=list(UP), output=11393, controls=params,
                population=result, assumptions=["symmetric filter", "six levels", "floating point reference",
                                                "linear sampling between octave texels"])
