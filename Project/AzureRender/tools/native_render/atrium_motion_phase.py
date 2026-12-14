"""Estimate a common start time for a group of translating opaque instances."""

import numpy as np


def fit_phase(curves, bounds):
    """Match observed AABBs to visible instances on one loop, in world units.

    Each curve contains key times, world centres, opacity and fixed half extent.
    The estimate uses no image data. Reject ambiguous nearest assignments rather
    than letting two observations share one instance.
    """
    boxes = np.asarray(bounds, dtype=float)
    if (boxes.ndim != 3 or boxes.shape[1:] != (2, 3) or len(boxes) == 0
            or len(curves) < len(boxes) or not np.isfinite(boxes).all()
            or np.any(boxes[:, 0] > boxes[:, 1])):
        raise ValueError("Expected one finite ordered box per observed instance")
    target = boxes.mean(axis=1)
    extent = (boxes[:, 1] - boxes[:, 0]) * .5
    tracks = []
    for curve in curves:
        times, pos, opacity, half = (np.asarray(v, dtype=float) for v in curve)
        if (times.ndim != 1 or len(times) < 2 or times[0] != 0 or np.any(np.diff(times) <= 0)
                or pos.shape != (len(times), 3) or opacity.shape != times.shape
                or half.shape != (3,) or np.any(half < 0) or np.any((opacity < 0) | (opacity > 1))
                or not all(np.isfinite(v).all() for v in (times, pos, opacity, half))
                or (tracks and tracks[0][0][-1] != times[-1])):
            raise ValueError("Expected finite, increasing keys with a common loop period")
        tracks.append((times, pos, opacity, half))

    duration = float(tracks[0][0][-1])
    size_error = np.linalg.norm(np.stack([c[3] for c in tracks])[:, None, :] - extent, axis=2)

    def evaluate(q):
        current = np.stack([np.stack([np.interp(q, t, column) for column in p.T], -1)
                            for t, p, _, _ in tracks], axis=1)
        visible = np.stack([np.interp(q, t, op) > .5 for t, _, op, _ in tracks], -1)
        # RMS error of the two opposite corners equals hypot(centre error, extent error).
        distance = np.hypot(np.linalg.norm(current[:, :, None, :] - target, axis=3), size_error)
        distance[~visible] = np.inf
        best = distance.argmin(axis=1)
        error = distance.min(axis=1)
        rms = np.sqrt(np.mean(error**2, axis=1))
        rms[np.any(np.diff(np.sort(best, axis=1), axis=1) == 0, axis=1)] = np.inf
        return rms, error, best

    # Clip timestamps are float32. Round the sample count in that precision
    # so a whole number of frames stays whole after conversion from seconds.
    frames = max(1, int(np.ceil(np.float32(duration * 60))))
    grid = np.linspace(0., duration, frames + 1)[:-1]
    coarse = np.concatenate([evaluate(grid[i:i+128])[0] for i in range(0, len(grid), 128)])
    if not np.isfinite(coarse).any():
        raise ValueError("No distinct visible matches in this loop")
    mid = grid[coarse.argmin()]
    fine = np.linspace(max(0., mid - .02), min(mid + .02, duration), 161)
    samples = np.unique(np.append(fine[fine < duration], mid))
    rms, errors, nodes = evaluate(samples)
    i = rms.argmin()
    return dict(phase=float(samples[i]), duration=duration, rms=float(rms[i]),
                zero=float(coarse[0]) if np.isfinite(coarse[0]) else None,
                distances=errors[i].tolist(), nodes=nodes[i].tolist())


def with_start_times(level, offsets):
    """Set initial times on selected non-locomotion animators without editing the input."""
    from copy import deepcopy

    result = deepcopy(level)
    selected = set()
    for node in result["nodes"]:
        key = node["id"]
        if key not in offsets:
            continue
        settings = node["components"].get("azure.animator", {}).get("data", {})
        phase = offsets[key]
        if (key in selected or settings.get("locomotion") is not False or not settings.get("asset")
                or not settings.get("state") or isinstance(phase, bool) or not isinstance(phase, (int, float))
                or not np.isfinite(phase) or phase < 0):
            raise ValueError("Expected a unique non-locomotion animator and a finite nonnegative time")
        settings["startTime"] = phase
        selected.add(key)
    if not selected or selected != set(offsets):
        raise ValueError("Unresolved animation selection")
    return result
