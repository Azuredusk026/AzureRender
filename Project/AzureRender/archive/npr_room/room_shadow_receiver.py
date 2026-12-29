"""Bake world-space lamp occlusion onto a horizontal tabletop and its beveled edge."""

import numpy as np
from PIL import Image, ImageDraw, ImageFilter


def _mesh(triangles):
    points = np.asarray(triangles, dtype=np.float64)
    if points.ndim != 3 or points.shape[1:] != (3, 3) or not len(points) or not np.isfinite(points).all():
        raise ValueError("Expected finite world-space triangles")
    return points


def _receiver(triangles, height, lamp):
    # Keep the upper surface and the narrow lip, excluding the underside.
    ys = triangles[:, :, 1]
    top = triangles[(ys.min(1) > height - .03) & (ys.max(1) > height - .008)]
    normals = np.cross(top[:, 1] - top[:, 0], top[:, 2] - top[:, 0])
    lengths = np.linalg.norm(normals, axis=1, keepdims=True)
    normals /= np.maximum(lengths, 1e-9)
    keep = (lengths[:, 0] > 1e-9) & (normals[:, 1] > -.01)
    vertices = top[keep].reshape(-1, 3)
    if not len(vertices):
        raise ValueError("Missing upward-facing receiver")

    # Share the offset at coincident edges so a bevel cannot split from the top.
    unique, inverse = np.unique(vertices.round(6), axis=0, return_inverse=True)
    inverse = inverse.reshape(-1)
    averaged = np.zeros_like(unique)
    np.add.at(averaged, inverse, np.repeat(normals[keep], 3, axis=0))
    averaged /= np.maximum(np.linalg.norm(averaged, axis=1, keepdims=True), 1e-8)
    positions = (vertices + averaged[inverse] * .00035).astype("f4")
    projected = lamp + (vertices - lamp) * ((height - lamp[1]) / (vertices[:, 1:2] - lamp[1]))
    xz = positions[:, [0, 2]]
    lower, extent = xz.min(0), np.ptp(xz, axis=0)
    if np.any(extent < 1e-6):
        raise ValueError("Receiver requires a horizontal footprint")
    uv = ((projected[:, [0, 2]] - lower) / extent).astype("f4")
    return positions, uv, lower, extent


def _blockers(triangles, height, ceiling):
    # A vertex on the light plane would project to infinity.
    ys = triangles[:, :, 1]
    valid = (ys.max(1) > height + .0005) & (ys.min(1) < ceiling)
    clipped = triangles[valid].copy()
    clipped[:, :, 1] = np.clip(clipped[:, :, 1], height, ceiling)
    return clipped


def _raster(draw, triangles, light, height, lower, extent, size, opacity):
    scale = (light[1] - height) / (light[1] - triangles[:, :, 1:2])
    origin = light[[0, 2]]
    xz = (origin + (triangles[:, :, [0, 2]] - origin) * scale - lower) / extent
    pixels = np.rint(xz * size).astype(np.int32)
    for triangle in pixels.reshape(-1, 6).tolist():
        draw.polygon(triangle, fill=opacity)


def bake(receiver, casters, lamp, *, width=1280, depth=896, weight=.68, shallow=None, radius=.041):
    """Return offset triangles, UVs and an 8-bit coverage map for fixed geometry, in metres.

    Inputs use a Y-up world frame. A separate call per independently hidden group
    allows the caller to switch coverage with the corresponding prop.
    """
    receiver = _mesh(receiver)
    height = receiver[:, :, 1].max()
    lamp = np.asarray(lamp, dtype=np.float64)
    if lamp.shape != (3,) or not np.isfinite(lamp).all() or lamp[1] <= height + .001:
        raise ValueError("Expected a lamp above the receiver")
    if (not 0 <= weight <= 1 or not np.isfinite(radius) or radius < 0
            or not isinstance(width, int) or not isinstance(depth, int) or min(width, depth) < 1):
        raise ValueError("Invalid shadow coverage parameters")
    positions, uv, lower, extent = _receiver(receiver, height, lamp)
    opaque = _blockers(_mesh(casters), height, lamp[1] - .001)
    if shallow is not None:
        shallow = _blockers(_mesh(shallow), height, lamp[1] - .001)
    size = np.array([width, depth])
    coverage = np.zeros((depth, width), dtype=np.float32)
    # Golden-angle disk samples approximate a finite lamp, independent of the camera.
    for index in range(13):
        angle = 2.39996323 * index
        sample = lamp + radius * np.sqrt(index / 12) * np.array([np.cos(angle), 0, np.sin(angle)])
        mask = Image.new("L", (width, depth))
        draw = ImageDraw.Draw(mask)
        if shallow is not None:
            _raster(draw, shallow, sample, height, lower, extent, size, 90)
        _raster(draw, opaque, sample, height, lower, extent, size, 255)
        coverage += np.asarray(mask, dtype=np.float32)
    coverage /= 13
    coords = np.stack(np.meshgrid(np.arange(width) / width, np.arange(depth) / depth), axis=-1) * extent + lower
    distance_squared = np.sum((coords - lamp[[0, 2]]) ** 2, axis=-1)
    strength = np.clip(1.05 - distance_squared / .96, .12, 1) * weight
    mask = Image.fromarray(np.uint8(np.minimum(coverage * strength, 255)))
    return positions, uv, mask.filter(ImageFilter.GaussianBlur(1.1))
