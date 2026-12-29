"""程序化暮林布景。颜色在图像生成时写入材质，角色动画独立于背景。"""
import math
import random

import numpy as np

from export_mesh import png


def twilight():
    width, height = 3072, 880
    rng = random.Random(49)
    a = np.linspace(-math.pi, math.pi, width, dtype=np.float32)[None, :]
    h = np.linspace(-.9, .9, height, dtype=np.float32)[:, None]
    canvas = np.zeros((height, width, 3), dtype=np.float32)
    glow = (.5 + .5 * np.sin(4 * a + .8)) * np.exp(-((h - .035) * 6) ** 2)
    color = lambda seq: np.array(seq, dtype=np.float32)
    canvas[:] = color([29, 38, 73]) + glow[:, :, None] * color([86, 50, 39])
    canvas += np.exp(-((h + .115) * 3.6) ** 2)[:, :, None] * color([46, 43, 47])

    def disk(theta, level, r, feather, rgb, amount):
        cx = round((theta / (2 * math.pi) + .5) * (width - 1))
        cy = round((level / 1.8 + .5) * (height - 1))
        bound = int((r + feather * 3) * 530 + 4)
        x, y = slice(max(0, cx - bound), cx + bound + 1), slice(max(0, cy - bound), cy + bound + 1)
        dist = np.hypot(a[:, x] - theta, h[y, :] - level)
        f = .5 - .5 * np.tanh((dist - r) / feather)
        canvas[y, x, :] += (amount * f[:, :, None]) * color(rgb)

    for i in range(620):
        disk(rng.uniform(-3.12, 3.12), rng.uniform(.035, .68), rng.uniform(.0003, .0023), .0013,
             [221, 200, 160], rng.uniform(.13, .64))
    # Diffused light through successive silhouettes. The backdrop is wrapped on a real cylinder.
    for i, (level, rgb) in enumerate([(-.008, [58, 61, 91]), (-.082, [45, 49, 76]),
                                       (-.143, [36, 38, 62]), (-.198, [26, 27, 48])]):
        ridge = level + .033 * np.sin(13 * a + i) + .028 * np.sin(5 * a + i * 2.8)
        for k in range(4):
            ridge += (.021 / (k + 1)) * np.sin(a * (19 + 25 * k) + rng.random() * 6)
        fade = (.5 - .5 * np.tanh((h - ridge) / (.013 + i * .0025)))[:, :, None]
        mist = np.exp(-((h - ridge + .047) * 19) ** 2)[:, :, None]
        canvas = canvas * (1. - fade) + fade * (color(rgb) + color([8, 12, 19]) * mist)
    for i in range(100):
        x = rng.uniform(-3.13, 3.13)
        r = rng.uniform(.018, .12)
        y = rng.uniform(.18, .51)
        low = y - rng.uniform(.14, .37)
        line = np.abs(a - x - .033 * np.sin(9 * h + i))
        tree = (.5 - .5 * np.tanh((line - r * .21) / .011)) * (.5 + .5 * np.tanh((h - low) / .03))
        canvas *= 1. - rng.uniform(.055, .29) * tree[:, :, None]
        disk(x, y, r, .05, [25, 29, 47], -rng.random() * .8)
    for i in range(148):
        x = rng.uniform(-3.12, 3.12)
        level = rng.uniform(-.27, .25)
        size = rng.uniform(.002, .016)
        power = rng.uniform(.13, .8) * (.35 if abs(x) < .18 else 1.)
        hue = rng.choice(([255, 154, 71], [255, 193, 99], [255, 157, 65], [96, 151, 252]))
        disk(x, level, size * 3.4, size * 3., hue, .13 * power)
        disk(x, level, size, max(.0016, size * .45), hue, power)
    canvas = np.maximum(canvas, color([26, 24, 44])) + color([2, 2, 3])
    seam = 34
    for j in range(seam):
        f = (j / seam) ** 1.3
        canvas[:, j] = canvas[:, j] * f + canvas[:, -1] * (1. - f)
    return png(width, height, [v.tobytes() for v in np.uint8(np.clip(canvas, 0, 255))])
