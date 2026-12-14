"""Depth-checked material diagnosis using camera-space triangles and G-buffer data."""
from copy import deepcopy

import numpy as np


def surface_mask(triangles, depth, focal, principal, near, tolerance):
    """Mark pixel centres whose perspective depth agrees with an observed surface.

    Camera axes are right, up and forward. Principal point uses top-left pixel
    boundaries. Only complete triangles in front of the near plane are tested.
    """
    xyz = np.asarray(triangles, dtype=float)
    image = np.asarray(depth, dtype=float)
    centre = np.asarray(principal, dtype=float)
    if (xyz.ndim != 3 or xyz.shape[1:] != (3, 3) or not np.isfinite(xyz).all()
            or centre.shape != (2,) or not np.isfinite(centre).all()
            or image.ndim != 2 or not image.size or not np.isfinite(image).all()
            or not np.isfinite([focal, near, tolerance]).all() or min(focal, near, tolerance) <= 0):
        raise ValueError("Expected camera-space triangles and finite projection and depth inputs")
    hit = np.zeros(image.shape, dtype=bool)
    bounds = np.array(image.shape[::-1]) - 1
    for tri in xyz:
        if np.any(tri[:, 2] < near):
            continue
        screen = tri[:, :2] / tri[:, 2, None] * [focal, -focal] + (centre - .5)
        low = np.maximum(0, np.ceil(screen.min(0)).astype(int))
        high = np.minimum(bounds, np.floor(screen.max(0)).astype(int))
        if np.any(low > high):
            continue
        a, b, c = screen
        u, v = b - a, c - a
        det = u[0] * v[1] - u[1] * v[0]
        if abs(det) < 1.e-9:
            continue
        rect = np.s_[low[1]:high[1]+1, low[0]:high[0]+1]
        y, x = np.ogrid[rect]
        x, y = x - a[0], y - a[1]
        s = (x * v[1] - y * v[0]) / det
        r = (y * u[0] - x * u[1]) / det
        inside = (s >= 0) & (r >= 0) & (s + r <= 1)
        d0, d1, d2 = tri[:, 2]
        inverse = (1 - s - r) / d0 + s / d1 + r / d2
        surface = np.divide(1., inverse, out=np.zeros_like(inverse), where=inside)
        hit[rect] |= inside & (np.abs(surface - image[rect]) < tolerance)
    return hit


def constant_albedo_trial(document, rgb):
    """Test the median sRGB base colour on an explicitly selected opaque material."""
    samples = np.asarray(rgb)
    if (samples.dtype != np.uint8 or samples.ndim != 2 or samples.shape[1] != 3
            or not len(samples) or len(document.get("materials", [])) != 1):
        raise ValueError("Expected nonempty RGB8 samples and one material")
    result = deepcopy(document)
    material = result["materials"][0]
    pbr = material.get("pbrMetallicRoughness", {})
    if (material.get("alphaMode", "OPAQUE") != "OPAQUE"
            or "baseColorFactor" in pbr or "baseColorTexture" not in pbr):
        raise ValueError("Expected an opaque base colour texture without an existing factor")
    v = np.median(samples, axis=0) / 255.
    linear = np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055)**2.4)
    del pbr["baseColorTexture"]
    pbr["baseColorFactor"] = [*linear.tolist(), 1.]
    return result
