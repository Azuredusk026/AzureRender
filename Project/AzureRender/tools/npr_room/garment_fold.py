"""Pose-space fold separation for articulated cloth, in mesh units."""

import numpy as np

from tools.npr_room.garment_orientation import orientation, signed_area


def unit(value):
    size = np.linalg.norm(value)
    if value.shape != (3,) or not np.isfinite(size) or size < 1.e-9:
        raise ValueError("Degenerate fold direction")
    return value / size


def smooth(t):
    x = np.clip(t, 0., 1.)
    return x*x*(3.-2.*x)


def separate(rest, points, linear, faces, along, influence, pivot, proximal, distal,
             *, radius, gap, limit):
    """Open the inside of a flexed joint along its angular bisector normal.

    The correction is parallel at all vertices. Projected area is therefore
    affine in the scalar offsets, including for uneven skinning transforms.
    """
    if (not np.isfinite([radius, gap, limit]).all() or not 0 < gap <= limit <= radius
            or points.shape != rest.shape or rest.shape != (len(rest), 3)
            or linear.shape != (len(rest), 3, 3) or pivot.shape != (3,)
            or along.shape != (len(rest),) or influence.shape != along.shape
            or faces.ndim != 2 or faces.shape[1] != 3 or faces.dtype.kind not in "iu"
            or not len(faces) or np.any(faces < 0) or np.any(faces >= len(rest))
            or np.any(influence < 0) or np.any(influence > 1)
            or not all(np.isfinite(x).all() for x in (rest, points, linear, along, influence, pivot))):
        raise ValueError("Invalid fold settings or geometry")
    arm, tip = unit(proximal), unit(distal)
    result = np.zeros_like(points, dtype=float)
    if arm @ tip <= 0:
        return result
    axis = unit(tip-arm)
    inside = (points-pivot) @ unit(arm+tip)
    side = (points-pivot) @ axis
    weight = (smooth(arm @ tip) * influence * smooth(inside/(radius*.25))
              * smooth(2.-np.abs(along)/radius))
    sign = np.sign(along)
    # A restricted shift across the fold, with no tangential motion at contact.
    # Place the separating plane halfway through the overlap. A plane fixed
    # at the joint biases compressed or asymmetrically weighted shells.
    contact = (weight > .5) & (np.abs(along) < radius)
    upper = side[contact & (along < 0.)].max(initial=-np.inf)
    lower = side[contact & (along > 0.)].min(initial=np.inf)
    if upper <= lower:
        return result
    center = (upper+lower)*.5
    penetration = gap*.5 - sign*(side-center)
    # Combine the flexion and overlap envelopes continuously at onset.
    shift = sign * weight * np.clip(penetration, 0., limit) * smooth((upper-lower)/gap)
    _, groups = np.unique(np.column_stack((rest, points)).round(6), axis=0, return_inverse=True)
    groups = groups.ravel()
    count = len(rest)
    free = np.ones(count, dtype=bool)
    free[groups[weight == 0.]] = False
    offsets = np.bincount(groups, weights=shift, minlength=count) / np.maximum(
        1, np.bincount(groups, minlength=count))
    offsets[~free] = 0.
    faces = faces[free[groups[faces]].any(1)]
    if not len(faces):
        return result
    indices = groups[faces]
    # Minimize edge strain only along the separating axis. Welded copies
    # share the same unknown. Keep a compliant attachment to the contact fit.
    pairs = np.unique(np.sort(np.column_stack((faces.ravel(), np.roll(faces, 1, 1).ravel())),1),axis=0)
    i, j = pairs.T
    lengths = np.linalg.norm(rest[i]-rest[j],axis=1)
    valid = lengths > 1.e-6
    i, j, lengths = i[valid], j[valid], lengths[valid]
    original = points[i]-points[j]
    a, b = groups[i], groups[j]
    degree = np.maximum(1, np.bincount(np.r_[a,b],minlength=count))
    anchor = offsets.copy()
    for _ in range(8):
        e = original + (offsets[a]-offsets[b])[:, None]*axis
        slope = (e @ axis)*(1.-lengths/np.maximum(np.linalg.norm(e,axis=1),1.e-9))
        force = np.bincount(a,weights=slope,minlength=count)-np.bincount(b,weights=slope,minlength=count)
        offsets -= free*(.65*force/degree+.15*(offsets-anchor))
        offsets = np.clip(offsets, -limit, limit)
    normal, area = orientation(rest, faces, linear)
    initial = signed_area(points, faces, normal)
    if np.any((area > 1.e-10) & (initial <= 0.)):
        raise ValueError("Fold needs an oriented input")
    corners = points[faces]
    edges = corners[:, [1, 2, 0]] - corners[:, [2, 0, 1]]
    grad = (np.cross(edges, normal[:, None]) @ axis) * free[indices]
    slack = np.minimum(initial*.5, .25*area) - initial
    norm = np.maximum(np.sum(grad*grad, axis=1), 1.e-15)
    for _ in range(96):
        violation = slack - np.sum(grad * offsets[indices], axis=1)
        bad = (violation > 1.e-12) & (area > 1.e-10)
        if not bad.any():
            break
        selected = indices[bad].ravel()
        delta = grad[bad] * (violation[bad]/norm[bad])[:, None]
        offsets += np.bincount(selected, weights=delta.ravel(), minlength=count) / np.maximum(
            1, np.bincount(selected, minlength=count))
        offsets = np.clip(offsets, -limit, limit)
    result = offsets[groups, None] * axis
    if np.any((area > 1.e-10) & (signed_area(points+result, faces, normal) <= 0)):
        raise ValueError("Fold constraints did not converge")
    return result

def align_normals(points, faces, linear, original, active):
    """Project interpolated normals into the incident face hemispheres."""
    if (active.shape != (len(points),) or active.dtype != bool or original.shape != points.shape
            or not np.isfinite(original).all() or np.any(np.linalg.norm(original,axis=1) < 1.e-9)):
        raise ValueError("Invalid normal field")
    selected = faces[active[faces].any(1)]
    if not len(selected):
        return np.zeros_like(points)
    def normalized(vec):
        return vec/np.maximum(np.linalg.norm(vec, axis=-1, keepdims=True), 1.e-12)
    a, b, c = points[selected].transpose(1,0,2)
    axis = normalized(np.cross(b-a,c-a))*np.sign(np.linalg.det(linear[selected].mean(1)))[:,None]
    v = normalized(np.einsum("ijk,ik->ij",linear,original))
    for _ in range(24):
        gap = .06 - np.einsum("ij,ij->i",v[selected].mean(1),axis)
        bad = gap > 1.e-6
        if not bad.any():
            break
        corners = selected[bad]
        n = v[corners]
        tangent = axis[bad,None]-n*np.sum(n*axis[bad,None],axis=2,keepdims=True)
        tangent *= active[corners,None]
        norm = np.maximum((tangent*tangent).sum((1,2)),1.e-8)
        delta = np.zeros_like(v)
        np.add.at(delta,corners,tangent*(gap[bad]*3/norm)[:,None,None])
        v = normalized(v+delta/np.maximum(1,np.bincount(corners.ravel(),minlength=len(v)))[:,None])
    delta = np.zeros_like(points, dtype=float)
    bind = np.linalg.solve(linear[active], v[active,:,None])[:,:,0]
    delta[active] = normalized(bind)-original[active]
    return delta
