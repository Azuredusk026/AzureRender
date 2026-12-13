"""Estimate a scalar transmission setting from registered linear-light measurements."""
from dataclasses import dataclass
import math

import numpy as np


@dataclass(frozen=True)
class Fit:
    setting: float
    samples: int
    low_error: float
    predicted_error: float


def fit_transmission(low, high, target, settings, *, min_response, mask=None):
    """Minimize absolute luminance error relative to each pixel's midpoint.

    The two endpoints must be measured with identical camera, lighting and
    exposure. Use a mask to exclude clipped pixels and reserve validation data.
    The returned error is a prediction under affine response, not a render.
    """
    start, end = settings
    if not (math.isfinite(start) and math.isfinite(end) and 0 <= start < end):
        raise ValueError("Expected increasing nonnegative finite settings")
    if not math.isfinite(min_response) or min_response <= 0:
        raise ValueError("A positive finite response floor is required")
    a, b, y = (np.asarray(v, dtype=np.float64) for v in (low, high, target))
    if a.ndim != 2 or a.shape != b.shape or a.shape != y.shape:
        raise ValueError("Expected matching luminance planes")
    if mask is not None:
        mask = np.asarray(mask)
        if mask.shape != a.shape or mask.dtype != np.bool_:
            raise ValueError("Expected a matching boolean mask")
        a, b, y = a[mask], b[mask], y[mask]
    if any(not np.isfinite(v).all() or np.any(v < 0) for v in (a, b, y)):
        raise ValueError("Invalid linear luminance")

    delta = b - a
    valid = delta >= min_response
    if not valid.any():
        raise ValueError("No measurable positive transmission response")
    delta, a, y = delta[valid], a[valid], y[valid]
    # |a + t * delta - y| / midpoint = weight * |t - ratio|.
    # This convex objective has a weighted median as a minimizer.
    ratio = (y - a) / delta
    weights = delta / (a + 0.5 * delta)
    order = np.argsort(ratio)
    cumulative = np.cumsum(weights[order])
    median = ratio[order[np.searchsorted(cumulative, cumulative[-1] / 2)]]
    t = float(np.clip(median, 0, 1))
    return Fit(float(start + t * (end - start)), len(delta),
               float(np.mean(weights * np.abs(ratio))),
               float(np.mean(weights * np.abs(ratio - t))))
