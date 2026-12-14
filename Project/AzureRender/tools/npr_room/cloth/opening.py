"""Measure a welded garment opening and its nearest closed body section."""
from collections import Counter, defaultdict, deque

import numpy as np


def _component(edges, start):
    neighbours = defaultdict(set)
    for i, j in edges:
        neighbours[i].add(j)
        neighbours[j].add(i)
    seen = set()
    pending = [start]
    while pending:
        i = pending.pop()
        if i in seen:
            continue
        if len(neighbours[i]) != 2:
            raise ValueError("Expected a closed, unbranched section")
        seen.add(i)
        pending.extend(neighbours[i] - seen)
    return sorted(seen)


def _topology(vertices, faces):
    _, first, groups = np.unique(vertices.round(6), axis=0, return_index=True, return_inverse=True)
    groups = groups.ravel()
    tri = groups[faces]
    counts = Counter(tuple(sorted((a, b))) for a, b in zip(tri.ravel(), np.roll(tri, 1, axis=1).ravel())
                     if a != b)
    return first, groups, counts


def boundary_distances(vertices, faces):
    """Count welded edge hops to the nearest open edge, or -1 for closed components."""
    first, groups, counts = _topology(vertices, faces)
    neighbours = defaultdict(set)
    distances = np.full(len(first), -1, dtype=int)
    for (i, j), count in counts.items():
        neighbours[i].add(j)
        neighbours[j].add(i)
        if count == 1:
            distances[i] = distances[j] = 0
    pending = deque(np.flatnonzero(distances == 0))
    while pending:
        i = pending.popleft()
        for j in neighbours[i]:
            if distances[j] < 0:
                distances[j] = distances[i] + 1
                pending.append(j)
    return distances[groups]


def boundary(vertices, faces, seed):
    """Return indices on the open edge loop containing the seed vertex."""
    if not 0 <= seed < len(vertices):
        raise ValueError("Invalid boundary vertex")
    first, groups, counts = _topology(vertices, faces)
    edges = [edge for edge, count in counts.items() if count == 1]
    keep = set(_component(edges, groups[seed]))
    return first[[pair for pair in edges if pair[0] in keep]]


def section(rim, edges, body):
    """Slice body triangles on the least-squares plane of the opening, in metres."""
    points = rim[np.unique(edges)]
    centre = points.mean(axis=0)
    _, scales, axes = np.linalg.svd(points - centre, full_matrices=False)
    if scales[1] < 1.e-8:
        raise ValueError("Degenerate opening")
    distances = (body - centre) @ axes[-1]
    # Assign points on the plane to the positive half-space. The two
    # straddling edges of each intersecting triangle supply one segment.
    mask = (distances.min(axis=1) < 0) & (distances.max(axis=1) >= 0)
    sides = distances[mask]
    tris = body[mask]
    if not len(tris):
        raise ValueError("No body section")
    i, j = np.where((sides < 0) != (np.roll(sides, -1, axis=1) < 0))
    k = (j + 1) % 3
    factor = sides[i, j] / (sides[i, j] - sides[i, k])
    hits = tris[i, j] + factor[:, None] * (tris[i, k] - tris[i, j])
    _, first, ids = np.unique(hits.round(6), axis=0, return_index=True, return_inverse=True)
    vertices = hits[first]
    lines = np.unique(np.sort(ids.reshape(-1, 2), axis=1), axis=0)
    lines = lines[lines[:, 0] != lines[:, 1]]
    if not len(lines):
        raise ValueError("Tangent body section")
    seed = np.argmin(np.linalg.norm(vertices[lines] - centre, axis=2))
    selected = _component(lines, lines.ravel()[seed])
    contour = vertices[lines[np.isin(lines[:, 0], selected)]]

    def perimeter(pairs):
        return float(np.linalg.norm(pairs[:, 1] - pairs[:, 0], axis=1).sum())

    return dict(opening=perimeter(rim[edges]), body=perimeter(contour),
                span=float(np.ptp((points - centre) @ axes[-1])), segments=len(contour))
