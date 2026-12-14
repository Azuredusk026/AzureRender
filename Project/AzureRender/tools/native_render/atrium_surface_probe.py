"""Depth-checked material diagnosis using camera-space triangles and G-buffer data."""
from copy import deepcopy

import numpy as np


def surface_mask(triangles, depth, focal, principal, near, tolerance):
    """Mark pixel centres whose perspective depth agrees with an observed surface.

    Camera axes are right, up and forward. Principal point uses top-left pixel
    boundaries. Only complete triangles in front of the near plane are tested.
    """
    xyz = np.asarray(triangles, dtype=float)
    image = np.asarray(depth, dtype=float)
    centre = np.asarray(principal, dtype=float)
    if (xyz.ndim != 3 or xyz.shape[1:] != (3, 3) or not np.isfinite(xyz).all()
            or centre.shape != (2,) or not np.isfinite(centre).all()
            or image.ndim != 2 or not image.size or not np.isfinite(image).all()
            or not np.isfinite([focal, near, tolerance]).all() or min(focal, near, tolerance) <= 0):
        raise ValueError("Expected camera-space triangles and finite projection and depth inputs")
    hit = np.zeros(image.shape, dtype=bool)
    bounds = np.array(image.shape[::-1]) - 1
    for tri in xyz:
        if np.any(tri[:, 2] < near):
            continue
        screen = tri[:, :2] / tri[:, 2, None] * [focal, -focal] + (centre - .5)
        low = np.maximum(0, np.ceil(screen.min(0)).astype(int))
        high = np.minimum(bounds, np.floor(screen.max(0)).astype(int))
        if np.any(low > high):
            continue
        a, b, c = screen
        u, v = b - a, c - a
        det = u[0] * v[1] - u[1] * v[0]
        if abs(det) < 1.e-9:
            continue
        rect = np.s_[low[1]:high[1]+1, low[0]:high[0]+1]
        y, x = np.ogrid[rect]
        x, y = x - a[0], y - a[1]
        s = (x * v[1] - y * v[0]) / det
        r = (y * u[0] - x * u[1]) / det
        inside = (s >= 0) & (r >= 0) & (s + r <= 1)
        d0, d1, d2 = tri[:, 2]
        inverse = (1 - s - r) / d0 + s / d1 + r / d2
        surface = np.divide(1., inverse, out=np.zeros_like(inverse), where=inside)
        hit[rect] |= inside & (np.abs(surface - image[rect]) < tolerance)
    return hit


def surface_owners(instances, depth, focal, principal, near, tolerance):
    """Assign one positive binding ID per pixel, 0 for misses and -1 for ties.

    Pass (binding ID, camera-space triangles) for each opaque instance. Use
    distinct IDs for different material overrides on the same source mesh.
    """
    owners = np.zeros(np.shape(depth), dtype=np.int32)
    for key, triangles in instances:
        if type(key) is not int or not 0 < key <= np.iinfo(owners.dtype).max:
            raise ValueError("Expected a positive int32 binding ID")
        hit = surface_mask(triangles, depth, focal, principal, near, tolerance)
        previous = owners[hit]
        owners[hit] = np.where((previous == 0) | (previous == key), key, -1)
    return owners


def rank_surfaces(owners, loss, native, local, region, limit=10):
    """Rank opaque bindings by additive loss on a common valid-window grid.

    All inputs are aligned to valid SSIM window centres. Each contribution
    uses the full grid size, including centres outside the selected region.
    Albedo differences measure the diagnostic view, which can include overlays.
    """
    ids, values, selected = map(np.asarray, (owners, loss, region))
    source, actual = map(np.asarray, (native, local))
    if (ids.ndim != 2 or not ids.size or ids.dtype.kind != "i" or ids.min() < -1
            or values.shape != ids.shape or not np.isfinite(values).all()
            or selected.shape != ids.shape or selected.dtype != bool
            or source.shape != ids.shape + (3,) or actual.shape != source.shape
            or source.dtype != np.uint8 or actual.dtype != np.uint8
            or type(limit) is not int or limit < 1):
        raise ValueError("Expected aligned owners, finite loss, RGB8 views and a region mask")
    keys, inverse, counts = np.unique(ids[selected], return_inverse=True, return_counts=True)
    contributions = np.bincount(inverse.ravel(), weights=values[selected]) / values.size
    order = sorted(np.flatnonzero(keys > 0), key=lambda i: -contributions[i])

    def summary(indices):
        return dict(pixels=int(counts[indices].sum()), loss=float(contributions[indices].sum()))

    rows = []
    for i in order[:limit]:
        hit = selected & (ids == keys[i])
        a, b = source[hit], actual[hit]
        rows.append(dict(id=int(keys[i]), **summary(i),
                         nativeMedian=np.median(a, axis=0).tolist(),
                         localMedian=np.median(b, axis=0).tolist(),
                         albedoMae=float(np.abs(a.astype(np.int16) - b).mean())))
    return dict(**summary(slice(None)), top=rows, other=summary(order[limit:]),
                unmatched=summary(keys == 0), ambiguous=summary(keys == -1))


def _median_linear(rgb):
    samples = np.asarray(rgb)
    if (samples.dtype != np.uint8 or samples.ndim != 2 or samples.shape[1] != 3
            or not len(samples)):
        raise ValueError("Expected nonempty RGB8 samples")
    v = np.median(samples, axis=0) / 255.
    return np.where(v <= .04045, v / 12.92, ((v + .055) / 1.055)**2.4)


def _albedo_trial(document, factor, keep_texture):
    if len(document.get("materials", [])) != 1:
        raise ValueError("Expected one material")
    result = deepcopy(document)
    material = result["materials"][0]
    pbr = material.get("pbrMetallicRoughness", {})
    if (material.get("alphaMode", "OPAQUE") != "OPAQUE"
            or "baseColorFactor" in pbr or "baseColorTexture" not in pbr):
        raise ValueError("Expected an opaque base colour texture without an existing factor")
    if not keep_texture:
        del pbr["baseColorTexture"]
    pbr["baseColorFactor"] = [*factor.tolist(), 1.]
    return result


def constant_albedo_trial(document, rgb):
    """Test the median sRGB base colour on an explicitly selected opaque material."""
    return _albedo_trial(document, _median_linear(rgb), keep_texture=False)


def tinted_albedo_trial(document, native, local):
    """Match median linear albedo on paired calibration pixels, retaining texture detail."""
    target, observed = _median_linear(native), _median_linear(local)
    if np.shape(native) != np.shape(local) or np.any(observed == 0) or np.any(target > observed):
        raise ValueError("Expected paired RGB8 samples with representable factors in [0, 1]")
    return _albedo_trial(document, target / observed, keep_texture=True)
