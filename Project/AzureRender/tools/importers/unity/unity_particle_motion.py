"""Integrate unweighted lifetime velocity curves into a bounded glTF displacement clip."""
from math import isinf
import numpy as np

from unity_window_surfaces import _number


def _keys(curve):
    scale = _number(curve["scalar"], -1000, 1000)
    mode = int(curve.get("minMaxState", 0))
    if not mode:
        return [(0., scale, 0., 0.)]
    rows = curve["maxCurve"]["m_Curve"]
    if mode != 1 or not 1 <= len(rows) <= 128:
        raise ValueError("Expected a bounded velocity curve or constant")

    def slope(raw):
        v = float(raw)
        return v if isinf(v) else _number(raw, -1.e6, 1.e6) * scale

    result = []
    for row in rows:
        t = _number(row["time"], 0, 1)
        if int(row.get("weightedMode", 0)) or result and t <= result[-1][0]:
            raise ValueError("Expected increasing, unweighted velocity keys")
        result.append((t, _number(row["value"], -1000, 1000) * scale,
                       slope(row.get("inSlope", 0)), slope(row.get("outSlope", 0))))
    return result


def _integrate(keys, times):
    # Constant extension at the ends. Infinite tangents mark held steps.
    result = np.minimum(times, keys[0][0]) * keys[0][1]
    for (a, va, _, ma), (b, vb, mb, _) in zip(keys, keys[1:]):
        dt = b - a
        u = np.clip((times-a) / dt, 0., 1.)
        if isinf(ma) or isinf(mb):
            result += dt * va * u
        else:
            blend = u**3 - .5*u**4
            result += dt * (va*(u-blend) + vb*blend +
                            dt*(ma*(.5*u**2 - 2*u**3/3 + .25*u**4) + mb*(.25*u**4-u**3/3)))
    return result + np.maximum(0., times - keys[-1][0]) * keys[-1][1]


def displacement_clip(model, modules):
    velocity = modules.get("VelocityModule", {})
    if velocity.get("enabled") != "1" or not any(int(velocity[k].get("minMaxState", 0)) == 1 for k in "xyz"):
        return
    duration = modules["InitialModule"]["startLifetime"]
    if velocity.get("inWorldSpace") == "1" or int(duration.get("minMaxState", 0)):
        raise ValueError("Particle velocity clip requires local space and fixed lifetime")
    axes = [_keys(velocity[k]) for k in "xyz"]
    # Merge original discontinuities with a regular grid at glTF precision.
    ts = sorted(set([i / 256 for i in range(257)] + [float(np.float32(row[0])) for keys in axes for row in keys]))
    times = np.asarray(ts)
    values = np.stack([_integrate(keys, times) for keys in axes], axis=1)
    values *= _number(duration["scalar"], .001, 3600)
    values[:, 2] *= -1
    if not np.isfinite(values).all() or np.max(np.abs(values)) > 1.e6:
        raise ValueError("Particle displacement outside the supported range")
    model.data["animations"].append({"name": "Displacement", "samplers": [
        {"input": model.accessor(times, "SCALAR"), "output": model.accessor(values, "VEC3"),
         "interpolation": "LINEAR"}], "channels": [{"sampler": 0, "target": {"node": 0, "path": "translation"}}]})
