"""Check captured effect streams against a world-space material trial."""
import numpy as np


def decode_streams(raw, vertices, indices):
    """Read consecutive float3+packed normal, float2 UV, RGBA8 and uint16 streams."""
    if (type(vertices) is not int or type(indices) is not int or vertices <= 0
            or indices <= 0 or indices % 3 or len(raw) != vertices * 28 + indices * 2):
        raise ValueError("Invalid vertex or triangle stream length")
    xyz = np.frombuffer(raw, "<f4", vertices * 4).reshape(-1, 4)[:, :3]
    uv = np.frombuffer(raw, "<f4", vertices * 2, vertices * 16).reshape(-1, 2)
    color = np.frombuffer(raw, "u1", vertices * 4, vertices * 24).reshape(-1, 4)
    faces = np.frombuffer(raw, "<u2", indices, vertices * 28)
    if faces.max() >= vertices or not np.isfinite(xyz).all() or not np.isfinite(uv).all():
        raise ValueError("Out-of-range index or nonfinite vertex attributes")
    return xyz, uv, color / 255., faces


def _array(value, shape):
    a = np.asarray(value, dtype=float)
    if a.shape != shape or not np.isfinite(a).all():
        raise ValueError(f"Expected finite values of shape {shape}")
    return a


def layer_uv(uv, layer, seconds):
    """Evaluate an unlit layer at the material clock time using row vectors."""
    coords = _array(uv, (len(uv), 2))
    speed = _array(layer["speed"], (2,))
    rotate = _array(layer["rotation"], (4,)).reshape(2, 2)
    scale = _array(layer["scaleOffset"], (4,))
    moved = coords + speed * _array(seconds, ()) - .5
    return (moved @ rotate + .5) * scale[:2] + scale[2:]


def projected_effect(xyz, transform, eye, projection, jitter_ndc, camera_bias):
    """Return unbiased world positions and biased clip coordinates for comparison.

    The 4x3 affine matrix and camera-relative 4x4 projection use row vectors.
    A positive bias moves the reference vertex towards the eye in metres.
    """
    local = _array(xyz, (len(xyz), 3))
    matrix = _array(transform, (4, 3))
    world = local @ matrix[:3] + matrix[3]
    delta = world - _array(eye, (3,))
    distance = np.linalg.norm(delta, axis=1, keepdims=True)
    bias = _array(camera_bias, ())
    if bias < 0 or np.any(distance <= bias):
        raise ValueError("Camera bias must be nonnegative and smaller than the vertex distance")
    view = _array(projection, (4, 4))
    clip = (delta * (1 - bias / distance)) @ view[:3] + view[3]
    clip[:, :2] += clip[:, 3:] * _array(jitter_ndc, (2,))
    return world, clip


def classify_albedo(native, composite, texture):
    """Separate large diagnostic RGB errors from direct texture sampling errors.

    The thresholds are diagnostic bins in 8-bit display codes. Agreement with
    a texture does not identify which later draw changed the diagnostic view.
    """
    a, b, c = map(np.asarray, (native, composite, texture))
    if (a.ndim != 2 or a.shape[1] != 3 or not len(a) or b.shape != a.shape
            or c.shape != a.shape or any(x.dtype != np.uint8 for x in (a, b, c))):
        raise ValueError("Expected three matching arrays of RGB8 samples")
    base = a.astype(np.int16)
    view_error = np.abs(base - b)
    texture_error = np.abs(base - c)
    large = view_error.max(axis=1) > 16
    agrees = texture_error.max(axis=1) <= 3
    return dict(samples=len(a), viewMae=float(view_error.mean()),
                textureMae=float(texture_error.mean()), largeViewError=int(large.sum()),
                textureAgrees=int((large & agrees).sum()))
