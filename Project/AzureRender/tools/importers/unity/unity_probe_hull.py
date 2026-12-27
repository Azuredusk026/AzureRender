"""Resample Unity's boundary faces along their per-vertex rays on a finite grid."""
from itertools import combinations

import numpy as np

from unity_mesh import position


# One grid step with full support and one step to fade to the environment.
BORDER = 2
INFINITE = (-1, -2, 0xffffffff, 0xfffffffe)


def _surface(indices, count):
    """Match each explicit outer triangle to one finite neighbour."""
    faces = {}
    for i, j, k, tip in indices:
        if min(i, j, k) < 0 or max(i, j, k) >= count or (tip not in INFINITE and not 0 <= tip < count):
            raise ValueError("Light probe hull references a missing position")
        if tip in INFINITE:
            face = tuple(sorted((i, j, k)))
            if face in faces or len(set(face)) != 3:
                raise ValueError("Repeated light probe hull face or vertex")
            faces[face] = []
    if not faces:
        return faces
    for row in indices:
        if row[3] in INFINITE:
            continue
        for face in combinations(sorted(row), 3):
            if face in faces:
                faces[face].extend(i for i in row if i not in face)
    if any(len(adjacent) != 1 for adjacent in faces.values()):
        raise ValueError("Expected one finite neighbour per light probe hull face")
    return {face: adjacent[0] for face, adjacent in faces.items()}


def _sample(points, triangle, rays, inside):
    """Solve P = sum(w_i * (p_i + t * ray_i)), where w_i are barycentric weights."""
    a, b, c = triangle
    u, v, w = rays
    ab, ac = b-a, c-a
    dv, dw = v-u, w-u
    n0 = np.cross(ab, ac)
    n1 = np.cross(dv, ac) + np.cross(ab, dw)
    n2 = np.cross(dv, dw)
    scale = np.linalg.norm(n0)
    if not scale:
        raise ValueError("Degenerate light probe hull face")
    sign = -1 if (inside-a) @ n0 > 0 else 1
    n0, n1, n2 = (n*(sign/scale) for n in (n0, n1, n2))
    minimum = min(rays @ n0)
    if minimum <= 1e-8:
        raise ValueError("Expected outward light probe hull rays")

    # The moving triangle's normal is n0 + t*n1 + t*t*n2. Coplanarity
    # gives a cubic, including quadratic and linear cases with no division
    # by the leading coefficient. Distances are measured in grid steps.
    d = points-a
    c0 = d @ n0
    c1 = d @ n1 - u @ n0
    c2 = d @ n2 - u @ n1
    c3 = -u @ n2
    lo = np.zeros(len(points))
    hi = np.full(len(points), BORDER/minimum)
    ok = (c0 > 0) & (c0 < BORDER)
    for _ in range(36):
        mid = (lo+hi)*.5
        front = ((c3*mid+c2)*mid+c1)*mid+c0 > 0
        lo = np.where(front, mid, lo)
        hi = np.where(front, hi, mid)
    t = hi[:, None]
    x, y, z = ab+t*dv, ac+t*dw, d-t*u
    n = np.cross(x, y)
    norm2 = (n*n).sum(axis=1)
    ok &= norm2 > 0
    denominator = np.where(ok, norm2, 1.)
    beta = (np.cross(z, y)*n).sum(axis=1)/denominator
    gamma = (np.cross(x, z)*n).sum(axis=1)/denominator
    bary = np.column_stack((1-beta-gamma, beta, gamma))
    ok &= (bary >= -1e-8).all(axis=1)
    ok &= np.linalg.norm(beta[:, None]*x + gamma[:, None]*y - z, axis=1) < 1e-7
    bary = np.clip(bary[ok], 0., 1.)
    bary /= bary.sum(axis=1, keepdims=True)
    distance = np.linalg.norm(points[ok] - bary @ triangle, axis=1)
    return ok, bary, np.clip(BORDER-distance, 0., 1.)


def extend_grid(coords, coefficients, indices, hull_rays, grid):
    faces = _surface(indices, len(coords))
    if not faces:
        return grid
    rays = np.asarray([position(v) for v in hull_rays])
    if rays.shape != coords.shape or not np.isfinite(rays).all():
        raise ValueError("Expected one finite hull ray per light probe")
    origin, spacing, dims, cells, valid, metadata = grid
    origin = origin - BORDER*spacing
    points = (coords-origin)/spacing
    shape = tuple(dims[::-1])
    cells = np.pad(cells.reshape(*shape, 27), [(BORDER, BORDER)]*3+[(0, 0)]).reshape(-1, 27)
    weights = np.pad(valid.reshape(shape).astype(float), BORDER).ravel()
    dims = dims + 2*BORDER
    for face, opposite in sorted(faces.items()):
        ids = list(face)
        triangle = points[ids]
        lo = np.maximum(0, np.floor(triangle.min(axis=0)).astype(int)-BORDER)
        hi = np.minimum(dims-1, np.ceil(triangle.max(axis=0)).astype(int)+BORDER)
        xyz = np.indices(hi-lo+1).reshape(3, -1).T + lo
        offsets = xyz[:, 0] + dims[0]*(xyz[:, 1]+dims[1]*xyz[:, 2])
        free = weights[offsets] == 0
        if not free.any():
            continue
        ok, bary, support = _sample(xyz[free], triangle, rays[ids], points[opposite])
        target = offsets[free][ok]
        cells[target] = bary @ coefficients[ids]
        weights[target] = support
    count = int(np.count_nonzero(weights))
    metadata.update(hullFaces=len(faces), interiorCells=int(valid.sum()),
                    hullCells=count-int(valid.sum()), validCells=count)
    return origin, spacing, dims, cells, weights, metadata
