"""Cosine-weighted visibility for static contact shadows on horizontal receivers."""
import numpy as np
from PIL import Image, ImageDraw, ImageFilter


def clip_height(polygons, y, sign):
    clipped = []
    for polygon in polygons:
        vertices = []
        for a, b in zip(polygon, np.roll(polygon, -1, axis=0)):
            first = sign*(a[1]-y) >= 0
            second = sign*(b[1]-y) >= 0
            if first:
                vertices.append(a)
            if first != second:
                vertices.append(a+(b-a)*((y-a[1])/(b[1]-a[1])))
        if len(vertices) >= 3:
            clipped.append(np.array(vertices))
    return clipped


def visibility_mask(casters, height, lower, extent, size, *, reach, samples):
    """Fraction of blocked sky within reach of a receiver, independent of the key light."""
    mesh = np.asarray(casters, dtype=float)
    lower, extent = np.asarray(lower), np.asarray(extent)
    if (mesh.ndim != 3 or mesh.shape[1:] != (3, 3) or not len(mesh)
            or len(size) != 2 or any(type(i) is not int or not 1 <= i <= 4096 for i in size)
            or lower.shape != (2,) or extent.shape != (2,) or np.any(extent <= 0.)
            or not all(np.isfinite(v).all() for v in (mesh, height, lower, extent, reach))
            or reach <= 0 or type(samples) is not int or not 1 <= samples <= 128):
        raise ValueError("Invalid local visibility domain")
    y = mesh[:, :, 1]
    near = mesh[(y.max(1) > height+1.e-6) & (y.min(1) < height+reach)]
    near = clip_height(near, height, 1)
    accum = np.zeros(size[::-1], dtype=np.uint16)
    for i in range(samples):
        r2 = (i+.5)/samples
        vertical = np.sqrt(1.-r2)
        angle = i*np.pi*(3.-np.sqrt(5.))
        slope = np.sqrt(r2)/vertical*np.array([np.cos(angle), np.sin(angle)])
        # Rays stop after a fixed world-space distance, including at grazing incidence.
        polys = clip_height(near, height+reach*vertical, -1)
        if not polys:
            continue
        image = Image.new("L", size)
        draw = ImageDraw.Draw(image)
        packed = np.concatenate(polys)
        xz = packed[:, [0, 2]] - (packed[:, 1:2]-height)*slope
        pixels = np.rint((xz-lower)/extent*size-.5).astype(int)
        start = 0
        for polygon in polys:
            draw.polygon(pixels[start:start+len(polygon)].ravel().tolist(), fill=255)
            start += len(polygon)
        accum += np.asarray(image)
    return np.asarray(Image.fromarray(np.rint(accum/samples).astype('uint8')).filter(
        ImageFilter.GaussianBlur(.85)))/255.


def combine_coverage(direct, blocked, strength):
    """Compose the local ambient term with a direct shadow in the same receiver UVs."""
    if (direct.shape != blocked.shape or direct.dtype != np.uint8 or not 0 <= strength <= 1
            or not np.isfinite(blocked).all() or (blocked < 0).any() or (blocked > 1).any()):
        raise ValueError("Invalid coverage input")
    return np.rint(direct+(255.-direct)*blocked*strength).astype(np.uint8)
