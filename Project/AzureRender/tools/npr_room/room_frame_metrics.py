"""Measure registered screen luminance and local-window structural similarity."""

import numpy as np


def luminance(rgb):
    array = np.asarray(rgb, dtype=np.float64)
    if array.ndim != 3 or array.shape[2] != 3 or not np.isfinite(array).all() or np.any((array < 0) | (array > 255)):
        raise ValueError("Frame requires finite RGB values in the screen range")
    return array @ [0.2126, 0.7152, 0.0722]


def frame_metrics(reference, sample):
    a, b = luminance(reference), luminance(sample)
    if a.shape != b.shape or min(a.shape) < 11:
        raise ValueError("SSIM needs matched frames or regions of at least eleven pixels per side")
    weights = np.exp(-np.arange(-5, 6, dtype=np.float64)**2/(2*1.5**2))
    weights /= weights.sum()

    def gaussian(image):
        height, width = image.shape
        horizontal = sum(weight*image[:, i:i+width-10] for i, weight in enumerate(weights))
        return sum(weight*horizontal[i:i+height-10] for i, weight in enumerate(weights))

    mu_a, mu_b = gaussian(a), gaussian(b)
    var_a = np.maximum(gaussian(a*a)-mu_a*mu_a, 0)
    var_b = np.maximum(gaussian(b*b)-mu_b*mu_b, 0)
    covariance = gaussian(a*b)-mu_a*mu_b
    c1, c2 = (.01*255)**2, (.03*255)**2
    score = ((2*mu_a*mu_b+c1)*(2*covariance+c2)
             / ((mu_a*mu_a+mu_b*mu_b+c1)*(var_a+var_b+c2)))
    return {"ssim": float(np.clip(score.mean(), -1, 1)),
            "referenceLuma": float(a.mean()), "sampleLuma": float(b.mean()),
            "lumaMAE": float(np.abs(a-b).mean()),
            "rgbMAE": float(np.abs(np.asarray(reference, dtype=np.float64)-sample).mean())}


def sampled_surface_gain(pairs):
    """Estimate a bounded linear base-color multiplier from paired material regions."""
    samples = []
    for reference, candidate in pairs:
        a, b = np.asarray(reference, dtype=np.float64), np.asarray(candidate, dtype=np.float64)
        if a.shape != b.shape or a.ndim != 3 or a.shape[2] != 3:
            raise ValueError("Surface gain requires matched RGB regions")
        mask = np.all((a >= 16) & (a <= 240) & (b >= 16) & (b <= 250), axis=2)
        if mask.sum() < 80:
            raise ValueError("Surface gain needs at least eighty unsaturated pixel pairs per sample")
        rgb = np.stack((a[mask], b[mask]))/255
        linear = np.where(rgb <= .04045, rgb/12.92, ((rgb+.055)/1.055)**2.4)
        samples.append(np.median(np.log(linear[0]/linear[1]), axis=0))
    if not samples:
        raise ValueError("Surface gain needs a registered material sample")
    return np.clip(np.exp(np.mean(samples, axis=0)), .16, 1).tolist()
