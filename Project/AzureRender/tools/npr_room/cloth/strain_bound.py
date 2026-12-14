"""Conservative per-edge strain bound for attenuation of one deformation track."""
import numpy as np


def minimum_strain(reference, edges, posed, contribution):
    """Relax each vertex coordinate to the interval between zero and full influence.

    reference is the unchanged source mesh. posed includes the full track.
    contribution is zero for locked vertices and uses the same world axes as posed.
    The result has one entry per frame and edge. A low bound cannot prove feasibility.
    """
    ref, full, delta = (np.asarray(value, dtype=float) for value in (reference, posed, contribution))
    pairs = np.asarray(edges)
    if (ref.ndim != 2 or ref.shape[1] != 3 or full.ndim != 3 or not len(full)
            or full.shape[1:] != ref.shape or delta.shape != full.shape
            or pairs.ndim != 2 or pairs.shape[1] != 2 or not len(pairs)
            or not np.issubdtype(pairs.dtype, np.integer)
            or pairs.min() < 0 or pairs.max() >= len(ref)
            or not all(np.isfinite(value).all() for value in (ref, full, delta))):
        raise ValueError("Invalid reference, topology or track")
    a, b = pairs.T
    lengths = np.linalg.norm(ref[a] - ref[b], axis=-1)
    if (lengths <= 0).any():
        raise ValueError("Zero reference edge")
    edge = full[:, a] - full[:, b]
    low = edge - np.maximum(delta[:, a], 0) + np.minimum(delta[:, b], 0)
    high = edge - np.minimum(delta[:, a], 0) + np.maximum(delta[:, b], 0)
    # Nearest point to the origin and farthest corner of each edge-vector box.
    nearest = np.linalg.norm(np.maximum(0, np.maximum(low, -high)), axis=-1)
    farthest = np.linalg.norm(np.maximum(np.abs(low), np.abs(high)), axis=-1)
    return np.maximum(0, np.maximum(nearest / lengths - 1, 1 - farthest / lengths))
