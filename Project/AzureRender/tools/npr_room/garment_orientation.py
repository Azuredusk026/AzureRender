"""Offline, pose-space area constraints for folded skinned cloth."""

import numpy as np


def neighborhood(rest, radius):
    """Collect a compact bind-space stencil across UV seams and adjacent lining."""
    if not np.isfinite(radius) or radius <= 0:
        raise ValueError("Expected a positive cloth radius")
    links = []
    for start in range(0, len(rest), 64):
        diff = rest[start:start+64, None] - rest[None, :]
        distance = np.einsum("ijk,ijk->ij", diff, diff)
        i, j = np.where(distance < radius**2)
        links.append((i+start, j, np.exp(-distance[i, j] / (.3*radius**2))))
    i, j, weights = (np.concatenate(parts) for parts in zip(*links))
    weights /= np.bincount(i, weights=weights)[i]
    return i, j, weights


def predict(rest, posed, linear, movable, graph):
    """Each neighbor transports its bind edge, conserving rigid motion and thickness."""
    i, j, weights = graph
    expected = np.einsum("ijk,ik->ij", linear[j], rest[i]-rest[j])
    step = np.zeros_like(posed)
    np.add.at(step, i, (expected + posed[j] - posed[i]) * weights[:, None])
    step[~movable] = 0.
    return step


def orientation(rest, faces, linear):
    """Transport each rest triangle by the mean local skin map, without translation."""
    a, b, c = rest[faces].transpose(1, 0, 2)
    maps = linear[faces].mean(axis=1)
    cross = np.cross(np.einsum("ijk,ik->ij", maps, b-a), np.einsum("ijk,ik->ij", maps, c-a))
    area = np.linalg.norm(cross, axis=1)
    return cross / np.maximum(area[:, None], 1.e-12), area


def signed_area(points, faces, axis):
    a, b, c = points[faces].transpose(1, 0, 2)
    return np.sum(np.cross(b-a, c-a) * axis, axis=1)


def relax(rest, posed, linear, faces, movable, *, fraction=.25, iterations=32):
    """Project inverted faces onto a minimum oriented area with welded UV seams.

    Corrections are world-space offsets. Callers own the choice of movable
    vertices, clip schedule and conversion back to morph coordinates.
    """
    if not 0 < fraction <= 1 or not 1 <= iterations <= 128:
        raise ValueError("Invalid area constraint settings")
    rest, posed, linear = (np.asarray(value, dtype=float) for value in (rest, posed, linear))
    faces, movable = np.asarray(faces), np.asarray(movable)
    count = len(rest)
    if (rest.shape != (count, 3) or posed.shape != rest.shape or linear.shape != (count, 3, 3)
            or movable.shape != (count,) or movable.dtype != bool
            or faces.ndim != 2 or faces.shape[1] != 3 or faces.dtype.kind not in "iu"
            or np.any(faces < 0) or np.any(faces >= count)
            or not all(np.isfinite(value).all() for value in (rest, posed, linear))):
        raise ValueError("Invalid cloth pose or topology")

    # Vertex splits at UV or hard-normal seams must share one displacement.
    # Panels coincident only in bind space can move independently.
    _, groups = np.unique(np.column_stack((rest, posed)).round(6), axis=0, return_inverse=True)
    groups = groups.reshape(-1)
    free = np.ones(count, dtype=bool)
    free[groups[~movable]] = False
    faces = faces[free[groups[faces]].any(axis=1)]
    indices = groups[faces]
    axis, area = orientation(rest, faces, linear)
    offset = np.zeros_like(posed)
    for _ in range(iterations):
        vertices = posed + offset[groups]
        gap = area*fraction - signed_area(vertices, faces, axis)
        active = gap > 1.e-10
        if not active.any():
            break
        corners = indices[active]
        points = vertices[faces[active]]
        opposite = points[:, [1, 2, 0]] - points[:, [2, 0, 1]]
        gradient = np.cross(opposite, axis[active, None]) * free[corners, None]
        slope = np.sum(gradient**2, axis=(1, 2))
        scale = gap[active] / np.maximum(slope, 1.e-12)
        step = np.zeros_like(offset)
        np.add.at(step, corners, gradient * scale[:, None, None])
        degree = np.bincount(corners.ravel(), minlength=count)
        offset += .85 * step / np.maximum(degree[:, None], 1)
    return offset[groups]
