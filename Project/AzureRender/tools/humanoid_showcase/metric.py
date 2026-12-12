"""Author a closed unit box with orthographic, metre-aligned repeating UVs."""
import io

import numpy as np
from PIL import Image, ImageDraw
from geometry import Model


def grid():
    # The left and top half strokes continue across the REPEAT seam.
    image = Image.new('RGB', (1024, 1024), '#7994a0')
    brush = ImageDraw.Draw(image)
    for i in range(11):
        x = round(1024*i/10)
        if i in (0, 10):
            width, color, tick = 13, '#c5d7d9', 0
        else:
            width, color, tick = (4, '#91acb4', 48) if i == 5 else (2, '#859faa', 28)
        brush.line((x, 0, x, 1024), color, width)
        brush.line((0, x, 1024, x), color, width)
        for start, end in [(0, tick), (1024, 1024-tick)]:
            brush.line((x, start, x, end), '#d3e3df', 6)
            brush.line((start, x, end, x), '#d3e3df', 6)
    for x in (0, 1024):
        for y in (0, 1024):
            brush.ellipse((x-16, y-16, x+16, y+16), '#e5eeeb')
    # Vector strokes keep the measured label independent of host fonts.
    for line in [(49, 72, 65, 54, 65, 101), (48, 101, 81, 101),
                 (98, 104, 98, 72, 112, 72, 119, 81, 119, 104),
                 (119, 81, 126, 72, 136, 72, 142, 81, 142, 104)]:
        brush.line(line, '#e5eeeb', 7)
    buf = io.BytesIO()
    image.resize((512, 512), Image.Resampling.LANCZOS).save(buf, format='PNG')
    return buf.getvalue()


def make_box(path, size):
    size = np.asarray(size, float)
    if not np.isfinite(size).all() or np.min(size) <= 0:
        raise ValueError('Box dimensions must be finite and positive')
    box = Model()
    box.g['asset']['extras'].update(sizeMetres=size.tolist(), tileMetres=1)
    texture = box.texture('Metre scale', grid())
    box.add('materials', dict(name='Metric enamel', pbrMetallicRoughness=dict(
        baseColorTexture=texture, metallicFactor=0, roughnessFactor=.89)))
    positions, normals, uv, indices = [], [], [], []
    for axis in range(3):
        for sign in (-1, 1):
            n = np.eye(3)[axis] * sign
            u = np.eye(3)[2 if axis == 0 else 0]
            v = np.cross(n, u)
            start = len(positions)
            for i, j in [(-1, -1), (1, -1), (1, 1), (-1, 1)]:
                pos = n + i*u + j*v
                positions.append(pos)
                normals.append(n)
                uv.append([np.dot(pos*size, u)/2, -np.dot(pos*size, v)/2])
            indices.extend(start+k for k in [0, 1, 2, 0, 2, 3])
    box.mesh('Metric box', dict(POSITION=positions, NORMAL=normals, TEXCOORD_0=uv), indices, 0)
    box.add('nodes', dict(name='Metric box', mesh=0))
    box.save(path)
