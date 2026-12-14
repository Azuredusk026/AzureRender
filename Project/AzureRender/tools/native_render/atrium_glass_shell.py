"""Probe whether camera rays intersect two sides of a thin refractive mesh."""
import math

import numpy as np


def interface_pairs(triangles, eye, max_path=.15):
    """Measure opposing crossings along triangle-centroid rays in world metres.

    A crossing is a geometric candidate. Opaque depth, draw order and pixel
    coverage determine whether the two surfaces actually contribute.
    """
    faces = np.asarray(triangles, dtype=np.float64)
    origin = np.asarray(eye, dtype=np.float64)
    if (faces.ndim != 3 or faces.shape[1:] != (3, 3) or not len(faces)
            or not np.isfinite(faces).all() or origin.shape != (3,)
            or not np.isfinite(origin).all() or not math.isfinite(max_path)
            or max_path <= .0001):
        raise ValueError("Expected finite world triangles, eye and maximum path")
    a = faces[:, 0]
    b, c = faces[:, 1] - a, faces[:, 2] - a
    normals = np.cross(b, c)
    norm = np.linalg.norm(normals, axis=1)
    if np.any(norm < 1e-12):
        raise ValueError("Degenerate triangle")
    centers = faces.mean(axis=1) - origin
    lengths = np.linalg.norm(centers, axis=1)
    if np.any(lengths < 1e-8):
        raise ValueError("Eye coincides with a triangle center")
    rays = centers / lengths[:, None]
    signed = np.einsum("ij,ij->i", normals, rays)
    weights = np.abs(signed) / lengths**2
    h = origin - a
    q = np.cross(h, b)
    numerator = np.einsum("ij,ij->i", c, q)
    paths = np.full(len(faces), np.inf)
    # Each source ray tests all triangles in its own instance. Bound temporary
    # memory while retaining the nearest distinct, oppositely facing crossing.
    for i, ray in enumerate(rays):
        p = np.cross(ray, c)
        det = np.einsum("ij,ij->i", b, p)
        inv = np.divide(1., det, where=np.abs(det) > 1e-12, out=np.zeros_like(det))
        u = np.einsum("ij,ij->i", p, h) * inv
        v = (q @ ray) * inv
        t = numerator * inv
        separation = np.abs(t - lengths[i])
        valid = ((u >= -1e-7) & (v >= -1e-7) & (u + v <= 1.0000001)
                 & (t > 0) & (det * signed[i] > 0) & (separation > .0001))
        paths[i] = separation[valid].min(initial=np.inf)
    paired = paths <= max_path
    return dict(triangles=len(faces), paired=int(paired.sum()),
                weightedFraction=float(weights[paired].sum() / weights.sum()) if weights.sum() else None,
                medianPathM=float(np.median(paths[paired])) if paired.any() else None)
