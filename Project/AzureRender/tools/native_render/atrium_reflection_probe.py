"""Measure linear scene color before and after the captured composite."""
import numpy as np


def unpack_hdr(packed):
    """Decode the unsigned R11G11B10 floating point channels through binary16."""
    values = np.asarray(packed)
    if values.dtype != np.dtype("<u4"):
        raise ValueError("Expected packed uint32 color")
    fields = ((0, 11), (11, 11), (22, 10))
    channels = []
    for offset, width in fields:
        code = (values >> offset) & ((1 << width) - 1)
        half = (code << (15 - width)).astype("<u2").view("<f2")
        channels.append(half.astype(float))
    result = np.stack(channels, axis=-1)
    if not np.isfinite(result).all():
        raise ValueError("Expected finite HDR values")
    return result


def pack_truncated(rgb):
    """Drop the four or five low mantissa bits of nonnegative half samples."""
    values = np.asarray(rgb)
    if (values.ndim < 1 or values.shape[-1] != 3 or values.dtype != np.dtype("<f2")
            or not np.isfinite(values).all() or np.any(values < 0)):
        raise ValueError("Expected nonnegative finite half precision RGB")
    bits = values.view("<u2").astype("<u4") & 0x7fff
    return ((bits[..., 0] >> 4) | ((bits[..., 1] >> 4) << 11)
            | ((bits[..., 2] >> 5) << 22))


def verify_composite(scene, focus, near, output, copied):
    """Validate the observed binary-alpha branch for a sub-half-pixel blur radius.

    The shader's diagnostic override must be off. The far contribution vanishes
    for a radius below 0.5. The near input then selects either source exactly.
    """
    if (not scene.size or scene.shape != focus.shape or scene.shape != output.shape
            or scene.shape != copied.shape or near.shape != scene.shape + (4,)
            or any(x.dtype != np.dtype("<u4") for x in (scene, output, copied))
            or not np.isfinite(focus).all() or np.max(np.abs(focus)) >= .5
            or not np.isin(near[..., 3], (0, 1)).all()):
        raise ValueError("Expected aligned targets, binary alpha and a subpixel radius")
    selected = near[..., 3] == 1
    expected = np.where(selected, pack_truncated(near[..., :3]), scene)
    return dict(pixels=scene.size, selected=int(selected.sum()),
                focusRange=[float(focus.min()), float(focus.max())],
                changed=int((scene != output).sum()), mismatches=int((expected != output).sum()),
                copyMismatches=int((output != copied).sum()))


def stage_delta(before, after):
    """Compare decoded luminance without equating HDR and display values."""
    if not before.size or before.shape != after.shape:
        raise ValueError("Expected matching color targets")
    weights = np.array([.2126, .7152, .0722])
    a, b = unpack_hdr(before) @ weights, unpack_hdr(after) @ weights
    return dict(changed=int((before != after).sum()), meanBefore=float(a.mean()),
                meanAfter=float(b.mean()), medianBefore=float(np.median(a)),
                medianAfter=float(np.median(b)), meanAbsolute=float(np.abs(a - b).mean()))
