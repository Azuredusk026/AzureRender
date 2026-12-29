"""Conservative per-edge strain bound for attenuation of one deformation track."""
import numpy as np


def _source_edges(reference, edges, posed):
    ref, full = (np.asarray(value, dtype=float) for value in (reference, posed))
    pairs = np.asarray(edges)
    if (ref.ndim != 2 or ref.shape[1] != 3 or full.ndim != 3 or not len(full)
            or full.shape[1:] != ref.shape
            or pairs.ndim != 2 or pairs.shape[1] != 2 or not len(pairs)
            or not np.issubdtype(pairs.dtype, np.integer)
            or pairs.min() < 0 or pairs.max() >= len(ref)
            or not np.isfinite(ref).all() or not np.isfinite(full).all()):
        raise ValueError("Invalid reference, topology or track")
    a, b = pairs.T
    lengths = np.linalg.norm(ref[a] - ref[b], axis=-1)
    if (lengths <= 0).any():
        raise ValueError("Zero reference edge")
    return full, a, b, lengths


def compare_strain(reference, edges, baseline, trial):
    """Use identical source edge IDs and rest lengths even when the trial changes its binding."""
    full, a, b, lengths = _source_edges(reference, edges, baseline)
    candidate = np.asarray(trial, dtype=float)
    if candidate.shape != full.shape or not np.isfinite(candidate).all():
        raise ValueError("A matching sample and vertex set is required")

    def strain(values):
        return np.abs(np.linalg.norm(values[:, a] - values[:, b], axis=-1) / lengths - 1)

    return strain(full), strain(candidate)


def minimum_strain(reference, edges, posed, contribution):
    """Relax each vertex coordinate to the interval between zero and full influence.

    reference is the unchanged source mesh. posed includes the full track.
    contribution is zero for locked vertices and uses the same world axes as posed.
    The result has one entry per frame and edge. A low bound cannot prove feasibility.
    """
    full, a, b, lengths = _source_edges(reference, edges, posed)
    delta = np.asarray(contribution, dtype=float)
    if delta.shape != full.shape or not np.isfinite(delta).all():
        raise ValueError("Invalid track contribution")
    edge = full[:, a] - full[:, b]
    low = edge - np.maximum(delta[:, a], 0) + np.minimum(delta[:, b], 0)
    high = edge - np.minimum(delta[:, a], 0) + np.maximum(delta[:, b], 0)
    # Nearest point to the origin and farthest corner of each edge-vector box.
    nearest = np.linalg.norm(np.maximum(0, np.maximum(low, -high)), axis=-1)
    farthest = np.linalg.norm(np.maximum(np.abs(low), np.abs(high)), axis=-1)
    return np.maximum(0, np.maximum(nearest / lengths - 1, 1 - farthest / lengths))
